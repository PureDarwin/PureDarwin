# opencl.nix - OpenCL.framework, Khronos' loader, which finds no platforms until a driver is listed in /etc/OpenCL/vendors
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, khronos-ocl-icd-loader
, opencl-headers
, targetTriple ? "x86_64-apple-darwin20.4"
}:

stdenv.mkDerivation {
  pname = "puredarwin-opencl";
  inherit (khronos-ocl-icd-loader) version src;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    install="/System/Library/Frameworks/OpenCL.framework/Versions/A/OpenCL"
    touch icd_cmake_config.h
    grep -oE '\bcl[A-Z][A-Za-z0-9]*' loader/linux/icd_exports.map | sort -u | sed 's/^/_/' > exports.txt
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -dynamiclib -O2 -fblocks \
      -isysroot "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -Wl,-exported_symbols_list,exports.txt \
      -install_name "$install" -compatibility_version 1.0.0 -current_version 1.0.0 \
      -I. -Iinclude -Iloader -I${opencl-headers.src} -DCL_TARGET_OPENCL_VERSION=300 -DCL_NO_NON_ICD_DISPATCH_EXTENSION_PROTOTYPES \
      -DOPENCL_ICD_LOADER_VERSION_MAJOR=3 -DOPENCL_ICD_LOADER_VERSION_MINOR=0 -DOPENCL_ICD_LOADER_VERSION_REV=7 \
      loader/icd*.c loader/linux/icd*.c \
      -lSystem -o OpenCL
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    framework="$out/System/Library/Frameworks/OpenCL.framework"
    install -Dm755 OpenCL "$framework/Versions/A/OpenCL"
    ln -s A "$framework/Versions/Current"
    ln -s Versions/Current/OpenCL "$framework/OpenCL"
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "OpenCL.framework over the Khronos ICD loader";
    inherit (khronos-ocl-icd-loader.meta) homepage;
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
