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

# PlistBuddy and scutil --get over CoreFoundation's property lists, and caffeinate. plutil and defaults are their own packages
stdenv.mkDerivation {
  pname = "puredarwin-plisttools";
  version = "0.1";

  src = ../../../src/Userspace/CLI/System/plisttools;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include -I${corefoundation}/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2 -Wall"
    LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5"
    $CC $CFLAGS -c plistcommon.c -o plistcommon.o
    for tool in PlistBuddy scutil; do
      $CC $CFLAGS -c $tool.c -o $tool.o
      $CC $LDFLAGS -o $tool $tool.o plistcommon.o -lCoreFoundation -lSystem
    done
    $CC $CFLAGS -c caffeinate.c -o caffeinate.o
    $CC $LDFLAGS -o caffeinate caffeinate.o -lSystem
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/bin $out/usr/libexec
    cp caffeinate $out/usr/bin/
    mkdir -p $out/usr/sbin
    cp scutil $out/usr/sbin/scutil
    cp PlistBuddy $out/usr/libexec/PlistBuddy
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "PlistBuddy, scutil --get and caffeinate for PureDarwin";
    platforms = platforms.unix;
  };
}
