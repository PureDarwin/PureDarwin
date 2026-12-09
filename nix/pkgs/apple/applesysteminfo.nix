# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, corefoundation
, src ? ../../../src/Frameworks/AppleSystemInfo
, targetTriple ? "x86_64-apple-darwin20.4" }:

stdenv.mkDerivation {
  pname = "puredarwin-applesysteminfo";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot "$SDK" -mmacosx-version-min=26.5 -Wall -O2 \
      -dynamiclib -install_name /System/Library/PrivateFrameworks/AppleSystemInfo.framework/Versions/A/AppleSystemInfo \
      -current_version 1 -compatibility_version 1 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      applesysteminfo.c -lCoreFoundation -lSystem -o AppleSystemInfo
    runHook postBuild
  '';

  installPhase = ''
    d=$out/System/Library/PrivateFrameworks/AppleSystemInfo.framework
    install -Dm755 AppleSystemInfo $d/Versions/A/AppleSystemInfo
    ln -s A $d/Versions/Current
    ln -s Versions/Current/AppleSystemInfo $d/AppleSystemInfo
  '';

  meta = {
    license = lib.licenses.mpl20;
    platforms = lib.platforms.unix;
  };
}
