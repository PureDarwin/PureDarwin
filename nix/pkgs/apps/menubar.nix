# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, fetchurl, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, corefoundation, foundation, libobjc, appkit, onyx2d, coretext, quartzcore
, coregraphics, applicationservices, coreservices, windowserver, openglFramework, mesa
, librsvg, iokit, audiotoolbox
, src ? ../../../src/Userspace/Argon/MenuBar
, wifiSrc ? ../../../src/Userspace/CLI/Network/wifiutil
, wifiHeaders ? ../../../src/Kernel/Extensions/Wireless/IO80211Family
, panelSrc ? ../../../src/Userspace/CLI/System/brightness
, cryptoHeaders ? ../../../src/Libraries/CommonCrypto/include
, targetTriple ? "x86_64-apple-darwin20.4" }:

stdenv.mkDerivation {
  pname = "puredarwin-menubar";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    common="-isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2"

    mkdir -p objs png
    # the protocol header is shared with AppKit
    cp ${../../../src/Frameworks/AppKit/PDMenuServer.h} PDMenuServer.h
    # the Wi-Fi backend and screens the menu bar, Settings and the installer share
    cp ${wifiSrc}/pdwifi.c ${wifiSrc}/pdwifi.h ${wifiSrc}/PDWiFiUI.m ${wifiSrc}/PDWiFiUI.h .
    # the built-in screen's level, as the brightness command has it
    cp ${panelSrc}/pdpanel.c ${panelSrc}/pdpanel.h .
    source ${../../lib/pcc.sh}
    for f in main.m MenuBarView.m StickyKeys.m AboutPanel.m WiFiMenu.m SoundMenu.m BatteryMenu.m BrightnessMenu.m CalendarMenu.m pdpanel.c pdwifi.c PDWiFiUI.m; do
      pcc $cc $common -x objective-c -fno-objc-arc -fblocks -Wall -Wno-deprecated-declarations \
        -I. -I${wifiHeaders} -I${cryptoHeaders} \
        -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
        -I${foundation}/usr/include -I${onyx2d}/usr/include -I${coretext}/usr/include \
        -I${quartzcore}/usr/include -I${applicationservices}/usr/include \
        -I${coregraphics}/usr/include -I${coreservices}/usr/include \
        -I${windowserver}/usr/include -I${mesa}/usr/include \
        -F${appkit}/System/Library/Frameworks -F${audiotoolbox}/System/Library/Frameworks -F${openglFramework}/System/Library/Frameworks \
        -c "$f" -o "objs/$(basename "$f" .m).o"
    done
    pcc_wait

    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib \
      -L${foundation}/usr/lib -L${appkit}/usr/lib -L${onyx2d}/usr/lib \
      -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${coregraphics}/usr/lib \
      -L${windowserver}/usr/lib -F${iokit}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      objs/*.o \
      -lAppKit -lQuartzCore -lCoreText -lCoreGraphics -lOnyx2D -lWindowServer \
      -lFoundation -framework IOKit -F${audiotoolbox}/System/Library/Frameworks -framework CoreAudio -lCoreFoundation -lobjc -lSystem \
      -o MenuBar

    # icons render at 1x and 2x, symbolic ones stay dark on the light bar
    for name in beak wifi volume search; do
      ${librsvg}/bin/rsvg-convert -w 16 -h 16 Resources/$name.svg -o png/$name.png
      ${librsvg}/bin/rsvg-convert -w 32 -h 32 Resources/$name.svg -o png/$name@2x.png
    done
    # the About window's logo, white for the dark appearance
    ${librsvg}/bin/rsvg-convert -w 192 -h 192 --keep-aspect-ratio Resources/logo.svg -o png/logo-large.png
    sed 's/#1B1B1B/#FFFFFF/g' Resources/logo.svg \
      | ${librsvg}/bin/rsvg-convert -w 192 -h 192 --keep-aspect-ratio -o png/logo-large-white.png
    ${librsvg}/bin/rsvg-convert -w 44 -h 44 Resources/search.svg -o png/search-large.png
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    app="$out/System/Library/CoreServices/MenuBar.app/Contents"
    install -Dm755 MenuBar "$app/MacOS/MenuBar"
    install -Dm644 Info.plist "$app/Info.plist"
    for l in *.lproj; do install -Dm644 -t "$app/Resources/$l" $l/*.strings; done
    install -Dm644 -t "$app/Resources" png/*.png
    install -Dm644 Resources/TRENTA-LICENSE "$app/Resources/TRENTA-LICENSE"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin system menu bar, the server AppKit apps publish their menus to";
    license = with licenses; [ mpl20 bsd2 cc-by-sa-40 ];
    platforms = platforms.unix;
  };
}
