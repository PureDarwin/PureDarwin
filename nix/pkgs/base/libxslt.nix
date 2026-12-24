# libxslt.nix - the XSLT and EXSLT libraries over PureDarwin's libxml2, as static archives
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, pkg-config
, darwinCrossToolchain
, nativeLd
, libSystem
, libxslt
, libxml2
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-libxslt";
  inherit (libxslt) version src;

  nativeBuildInputs = [ pkg-config ];

  configurePhase = ''
    runHook preConfigure
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export CPPFLAGS="-I${libSystem}/usr/include"
    export CFLAGS="-O2 -isysroot $SDK -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector"
    export LDFLAGS="-isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    export LIBXML_CFLAGS="-I${libxml2}/include/libxml2" LIBXML_LIBS="-L${libxml2}/lib -lxml2"
    ./configure --host=${targetTriple} --build=$(cc -dumpmachine) --prefix=$out \
      --disable-shared --enable-static --without-python --without-crypto --without-plugins --without-debugger
    runHook postConfigure
  '';

  # the libraries alone, xsltproc would run nowhere in this build
  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES -C libxslt
    make -j$NIX_BUILD_CORES -C libexslt
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make -C libxslt install
    make -C libexslt install
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "libxslt and libexslt, cross-built for PureDarwin";
    platforms = lib.platforms.unix;
  };
}
