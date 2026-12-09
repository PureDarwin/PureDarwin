# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, corefoundation
, src ? ../../../src/Frameworks/MobileDevice
, targetTriple ? "x86_64-apple-darwin20.4" }:

stdenv.mkDerivation {
  pname = "puredarwin-mobiledevice";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot "$SDK" -mmacosx-version-min=26.5 -Wall -O2 \
      -dynamiclib -install_name /System/Library/PrivateFrameworks/MobileDevice.framework/Versions/A/MobileDevice \
      -current_version 1 -compatibility_version 1 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      mobiledevice.c -lCoreFoundation -lSystem -o MobileDevice
    runHook postBuild
  '';

  installPhase = ''
    d=$out/System/Library/PrivateFrameworks/MobileDevice.framework
    install -Dm755 MobileDevice $d/Versions/A/MobileDevice
    ln -s A $d/Versions/Current
    ln -s Versions/Current/MobileDevice $d/MobileDevice
  '';

  meta = {
    license = lib.licenses.mpl20;
    platforms = lib.platforms.unix;
  };
}
