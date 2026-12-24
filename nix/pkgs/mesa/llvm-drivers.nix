# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, appleSdk
, ldid
, llvm
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# LLVM for Mesa and Metal.framework, which run inside other people's processes. libLLVM.dylib exports thousands of
# weak C++ names, and dyld gives every image in a process the same copy of a weak name, so an app that carries its
# own LLVM had its functions called by ours. This one exports the C API and the few C++ names the drivers use,
# none of them weak. The compilers keep libLLVM.dylib
stdenv.mkDerivation {
  pname = "puredarwin-llvm-drivers";
  inherit (llvm) version;

  outputs = [ "out" "dev" ];
  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    TOOL=${darwinCrossToolchain}/bin/${targetTriple}
    $TOOL-nm -gUj ${llvm}/usr/lib/libLLVM.dylib | grep '^_LLVM' > exports
    grep -v '^#' ${./llvm-drivers.exports} >> exports
    $TOOL-clang++ -isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -dynamiclib -install_name /usr/lib/libLLVMDrivers.dylib -compatibility_version 1 \
      -current_version ${lib.versions.major llvm.version} \
      -Wl,-exported_symbols_list,exports -Wl,-dead_strip -Wl,-x -Wl,-no_warn_inits \
      ${llvm}/usr/lib/libLLVM*.a -lc++ -lc++abi -lSystem -o libLLVMDrivers.dylib
    ${ldid}/bin/ldid -S libLLVMDrivers.dylib
    if $TOOL-nm -m libLLVMDrivers.dylib | grep ' weak external ' | grep -v undefined; then
      echo "libLLVMDrivers.dylib exports weak names, an app's own LLVM would replace them" >&2
      exit 1
    fi
    runHook postBuild
  '';

  # SmallVector's grow function is a weak template instance, so the drivers link their own hidden copy of it
  installPhase = ''
    runHook preInstall
    install -Dm755 libLLVMDrivers.dylib $out/usr/lib/libLLVMDrivers.dylib
    mkdir -p $dev/usr/lib $dev/usr/bin
    ln -s $out/usr/lib/libLLVMDrivers.dylib $dev/usr/lib/
    ln -s ${llvm}/usr/include $dev/usr/include
    sed "s|-lLLVM-${lib.versions.major llvm.version}|-L$dev/usr/lib -lLLVMDrivers -Wl,-load_hidden,${llvm}/usr/lib/libLLVMSupport.a|
      s|libLLVM-${lib.versions.major llvm.version}.dylib|libLLVMDrivers.dylib|" ${llvm}/usr/bin/llvm-config > $dev/usr/bin/llvm-config
    grep -q lLLVMDrivers $dev/usr/bin/llvm-config
    chmod +x $dev/usr/bin/llvm-config
    runHook postInstall
  '';

  dontFixup = true;

  passthru.licenceSource = llvm.src;

  meta = llvm.meta // {
    description = "LLVM ${llvm.version} for the graphics drivers, with only the names they use exported";
    license = with lib.licenses; [ ncsa asl20 llvm-exception ];
  };
}
