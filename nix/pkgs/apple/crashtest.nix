# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

# crashtest, programs that crash on purpose for crashreporterd, and libnofp, a dylib without frame pointers
stdenv.mkDerivation {
  pname = "puredarwin-crashtest";
  version = "0.1";

  src = lib.fileset.toSource {
    root = ../../../src/Tests/crash;
    fileset = ../../../src/Tests/crash;
  };

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -g -Wall"
    LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5"
    DYLDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-platform_version,macos,26.5,26.5"
    $CC $CFLAGS -O2 -fomit-frame-pointer -c nofp.c -o nofp.o
    $CC $DYLDFLAGS -dynamiclib -install_name /usr/local/lib/libnofp.dylib -o libnofp.dylib nofp.o -lSystem
    $CC $CFLAGS -O1 -c crashtest.c -o crashtest.o
    $CC $LDFLAGS -o crashtest crashtest.o libnofp.dylib -lSystem
    ${darwinCrossToolchain}/bin/dsymutil crashtest -o crashtest.dSYM
    ${darwinCrossToolchain}/bin/dsymutil libnofp.dylib -o libnofp.dylib.dSYM
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 crashtest $out/usr/local/bin/crashtest
    install -Dm755 libnofp.dylib $out/usr/local/lib/libnofp.dylib
    # the dSYMs stay out of the guest, pdsymbolicate reads them on the host
    mkdir -p $out/share/crashtest
    cp -r crashtest.dSYM libnofp.dylib.dSYM $out/share/crashtest/
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta.platforms = lib.platforms.unix;
}
