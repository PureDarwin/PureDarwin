# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, libSystem, corefoundation, iokit, appleSdk
, xnuIokitHeaders ? ../../../src/Kernel/xnu/iokit
, src ? ../../../src/Userspace/CLI/System/displaymode
, targetTriple ? "x86_64-apple-darwin20.4" }:

# displaymode: lists displays and modes with their refresh, switches and keeps a mode per display,
# adds CVT modes and installs EDID overrides, with the boot job that puts them back
stdenv.mkDerivation {
  pname = "puredarwin-displaymode";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;
  doCheck = true;
  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $SDK -F$SDK/System/Library/Frameworks -I${libSystem}/usr/include -I${corefoundation}/include -I${xnuIokitHeaders} -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -mmacosx-version-min=26.5 -Wall -O2"
    LDFLAGS="-isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -F${iokit}/System/Library/Frameworks -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -framework IOKit -lCoreFoundation -lSystem"
    $CC $CFLAGS -c displaymode.c -o displaymode.o
    $CC $CFLAGS -c cvt.c -o cvt.o
    $CC $LDFLAGS -o displaymode displaymode.o cvt.o
    runHook postBuild
  '';
  # the CVT formula checked on the build host against published VESA timings
  checkPhase = ''
    ${stdenv.cc}/bin/cc -O2 -o cvt_test cvt_test.c cvt.c -lm
    ./cvt_test
  '';
  installPhase = ''
    install -Dm755 displaymode $out/usr/sbin/displaymode
    install -Dm644 org.puredarwin.displaymode.plist $out/System/Library/LaunchDaemons/org.puredarwin.displaymode.plist
  '';
  meta = with lib; {
    description = "Display modes, refresh rates, CVT timings and EDID overrides for PureDarwin";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
