# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, libSystem, corefoundation, iokit, appleSdk
, xnuIokitHeaders ? ../../../src/Kernel/xnu/iokit
, src ? ../../../src/Userspace/CLI/System/brightness
, targetTriple ? "x86_64-apple-darwin20.4" }:

# brightness: the built-in screen's brightness, and turning that screen off and on
stdenv.mkDerivation {
  pname = "puredarwin-brightness";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;
  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $SDK -F$SDK/System/Library/Frameworks -I${libSystem}/usr/include -I${corefoundation}/include -I${xnuIokitHeaders} -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -mmacosx-version-min=26.5 -Wall -O2"
    LDFLAGS="-isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -F${iokit}/System/Library/Frameworks -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -framework IOKit -lCoreFoundation -lSystem"
    $CC $CFLAGS $LDFLAGS -o brightness brightness.c pdpanel.c
    runHook postBuild
  '';
  installPhase = ''
    install -Dm755 brightness $out/usr/bin/brightness
  '';
  meta = with lib; {
    description = "Brightness and power of the built-in screen for PureDarwin";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
