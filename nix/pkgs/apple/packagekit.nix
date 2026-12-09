# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, corefoundation, foundation, libobjc
, src ? ../../../src/Frameworks/PackageKit
, targetTriple ? "x86_64-apple-darwin20.4" }:

stdenv.mkDerivation {
  pname = "puredarwin-packagekit";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot "$SDK" -mmacosx-version-min=26.5 -Wall -O2 \
      -x objective-c -fno-objc-arc -fblocks -I${libSystem}/usr/include -I${libobjc}/usr/include \
      -I${corefoundation}/include -I${foundation}/usr/include \
      -dynamiclib -install_name /System/Library/PrivateFrameworks/PackageKit.framework/Versions/A/PackageKit \
      -current_version 1 -compatibility_version 1 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${libobjc}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      PackageKit.m -lFoundation -lCoreFoundation -lobjc -lSystem -o PackageKit
    runHook postBuild
  '';

  installPhase = ''
    d=$out/System/Library/PrivateFrameworks/PackageKit.framework
    install -Dm755 PackageKit $d/Versions/A/PackageKit
    ln -s A $d/Versions/Current
    ln -s Versions/Current/PackageKit $d/PackageKit
  '';

  meta = {
    license = lib.licenses.mpl20;
    platforms = lib.platforms.unix;
  };
}
