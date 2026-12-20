# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

# defaults, clean-room from the public defaults(1) man page, through CFPreferences
stdenv.mkDerivation {
  pname = "puredarwin-defaults";
  version = "0.1";

  src = ../../../src/Userspace/CLI/System/defaults;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include -I${corefoundation}/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2 -Wall -Wno-deprecated-declarations"
    LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5"
    $CC $CFLAGS -c defaults.c -o defaults.o
    $CC $LDFLAGS -o defaults defaults.o -lCoreFoundation -lSystem
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm555 defaults $out/usr/bin/defaults
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "defaults for PureDarwin";
    platforms = platforms.unix;
  };
}
