# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, zip
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-zip";
  inherit (zip) version src patches;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"

    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    cflags="-isysroot $DARWIN_SDK_ROOT -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I. -I${libSystem}/usr/include"
    ldflags="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    # unix/configure probes the build host, so name the defines it would find
    # on Darwin instead of running it.
    make -f unix/Makefile zips -j$NIX_BUILD_CORES \
      CC="$cc" CPP="$cc -E" \
      AR="${darwinCrossToolchain}/bin/${targetTriple}-ar" \
      RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib" \
      CFLAGS="-O2 -Wall -DUNIX -DHAVE_DIRENT_H -DHAVE_TERMIOS_H -DHAVE_UTIME_H -DHAVE_UTIMBUF $cflags" \
      LFLAGS1="$ldflags" \
      LFLAGS2=""

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    mkdir -p $out/bin $out/share/man/man1
    cp zip $out/bin/zip
    cp man/zip.1 $out/share/man/man1/zip.1

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Info-ZIP zip, cross-built for PureDarwin";
    platforms = platforms.unix;
  };
}
