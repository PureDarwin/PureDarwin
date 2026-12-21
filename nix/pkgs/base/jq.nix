# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, jq
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-jq";
  inherit (jq) version src;
  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export CPPFLAGS="-I${libSystem}/usr/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT --ld-path=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -lSystem"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"

    ./configure --host=${targetTriple} --build="$(cc -dumpmachine)" --prefix=/usr --disable-shared --enable-static
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 jq $out/usr/bin/jq
    runHook postInstall
  '';

  dontFixup = true;
  meta = {
    description = "jq, the JSON processor, for PureDarwin";
    license = lib.licenses.mit;
    platforms = lib.platforms.unix;
  };
}
