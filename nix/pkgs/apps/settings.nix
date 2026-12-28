# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, fetchurl, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, corefoundation, foundation, libobjc, appkit, onyx2d, coretext, quartzcore
, coregraphics, applicationservices, coreservices, windowserver, openglFramework, mesa
, librsvg, iokit, audiotoolbox, carbon, security, python3
, accountsSrc ? ../../../src/Userspace/Argon/loginwindow

, src ? ../../../src/Userspace/Argon/Settings
, wifiSrc ? ../../../src/Userspace/CLI/Network/wifiutil
, wifiHeaders ? ../../../src/Kernel/Extensions/Wireless/IO80211Family
, panelSrc ? ../../../src/Userspace/CLI/System/brightness
, cryptoHeaders ? ../../../src/Libraries/CommonCrypto/include
, targetTriple ? "x86_64-apple-darwin20.4" }:

stdenv.mkDerivation {
  pname = "puredarwin-settings";
  version = "0.1";
  inherit src;
  nativeBuildInputs = [ python3 ];
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    common="-isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2"

    mkdir -p objs png
    # the desktop picture settings and drawing the Dock uses, so all three agree
    cp ${../../../src/Userspace/Argon/Dock/PDDesktopPicture.h} PDDesktopPicture.h
    # what the compositor is told, the menu bar sends the same at login
    cp ${../../../src/Userspace/Argon/MenuBar/PDAccessibilityState.h} PDAccessibilityState.h
    # the Wi-Fi backend and screens the menu bar, Settings and the installer share
    cp ${wifiSrc}/pdwifi.c ${wifiSrc}/pdwifi.h ${wifiSrc}/PDWiFiUI.m ${wifiSrc}/PDWiFiUI.h .
    source ${../../lib/pcc.sh}
    # the built-in screen's level, as the brightness command has it
    cp ${panelSrc}/pdpanel.c ${panelSrc}/pdpanel.h .
    # the Users & Groups pane asks pdaccountsd, as passwd and dsuser do
    cp ${accountsSrc}/pdaccounts_client.c ${accountsSrc}/pdaccounts_client.h .
    for f in main.m SettingsView.m SettingsData.m AccountSheet.m SoundPane.m pdwifi.c PDWiFiUI.m pdaccounts_client.c pdpanel.c pdsys.c amdgpu_ids.c; do
      pcc $cc $common -x objective-c -fno-objc-arc -fblocks -Wall -Wno-deprecated-declarations \
        -I. -I${wifiHeaders} -I${cryptoHeaders} \
        -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
        -I${foundation}/usr/include -I${onyx2d}/usr/include -I${coretext}/usr/include \
        -I${quartzcore}/usr/include -I${applicationservices}/usr/include \
        -I${coregraphics}/usr/include -I${coreservices}/usr/include \
        -I${windowserver}/usr/include -I${mesa}/usr/include \
        -F${appkit}/System/Library/Frameworks -F${audiotoolbox}/System/Library/Frameworks -F${openglFramework}/System/Library/Frameworks \
        -F${carbon}/System/Library/Frameworks -F${security}/System/Library/Frameworks \
        -c "$f" -o "objs/$(basename "$f" .m).o"
    done
    pcc_wait

    # Bind NSObject to its defining library even when the build's
    # CoreFoundation re-exports it and the installed one does not.
    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib \
      -L${foundation}/usr/lib -L${appkit}/usr/lib -L${onyx2d}/usr/lib \
      -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${coregraphics}/usr/lib \
      -L${windowserver}/usr/lib -F${iokit}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -F${carbon}/System/Library/Frameworks \
      -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox \
      -Wl,-dylib_file,/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices:${coreservices}/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices \
      objs/*.o \
      -framework Carbon -lAppKit -lQuartzCore -lCoreText -lCoreGraphics -lOnyx2D -lWindowServer \
      -lFoundation -framework IOKit -F${audiotoolbox}/System/Library/Frameworks -framework CoreAudio -lobjc -lCoreFoundation -lSystem \
      -F${security}/System/Library/Frameworks -framework Security \
      -o Settings

    # the settings helper: the relay Settings starts and the service launchd runs as root for it (settings-service.c)
    helperflags="-isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2 -Wall
      -Wno-deprecated-declarations -I. -I${libSystem}/usr/include -fuse-ld=${nativeLd}/bin/ld -nostdlib
      -L${libSystem}/usr/lib -F${security}/System/Library/Frameworks
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib
      -Wl,-platform_version,macos,26.5,26.5"
    $cc $helperflags settings-service.c -framework Security -lSystem -o settings-service
    $cc $helperflags pdsettings.c -lSystem -o pdsettings
    # launchd reads only binary Info.plists for root services
    python3 -c 'import plistlib,sys; plistlib.dump(plistlib.load(open(sys.argv[1],"rb")), open(sys.argv[2],"wb"), fmt=plistlib.FMT_BINARY)' \
      pdsettings-service-Info.plist service-Info.bplist

    # tile icons at twice their 30px, symbolic ones and the logo turned white for coloured backs
    for svg in Resources/colour/*.svg; do
      ${librsvg}/bin/rsvg-convert -w 60 -h 60 "$svg" -o "png/$(basename "$svg" .svg).png"
    done
    for svg in Resources/symbolic/*.svg; do
      name=$(basename "$svg" .svg)
      # the logo colours its path itself, the symbolic icons inherit the root's fill
      if [ "$name" = beak ]; then
        sed -e 's/fill="black"/fill="#ffffff"/g' "$svg" > white.svg
      elif [ "$name" = search ]; then
        cp "$svg" white.svg
      else
        sed -e 's/<svg /<svg fill="#ffffff" /' "$svg" > white.svg
      fi
      if [ "$name" = beak ]; then name=beak-white; size=400; else size=48; fi
      ${librsvg}/bin/rsvg-convert -w $size -h $size --keep-aspect-ratio white.svg -o "png/$name.png"
    done
    # the bundle icon Lookout, Finder and the About panel show, from the Dock's artwork
    ${librsvg}/bin/rsvg-convert -w 256 -h 256 Resources/colour/settings.svg -o AppIcon.png
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    app="$out/Applications/Settings.app/Contents"
    install -Dm755 Settings "$app/MacOS/Settings"
    install -Dm644 Info.plist "$app/Info.plist"
    for l in *.lproj; do install -Dm644 -t "$app/Resources/$l" $l/*.strings; done
    install -Dm644 AppIcon.png "$app/Resources/AppIcon.png"
    install -Dm644 -t "$app/Resources" png/*.png
    install -Dm644 Resources/TRENTA-LICENSE "$app/Resources/TRENTA-LICENSE"
    # under /Applications (launchd starts root services only from there), hidden by its dot, only root may own it
    helper="$out/Applications/.PDSettings.app/Contents"
    install -Dm755 pdsettings "$helper/MacOS/pdsettings"
    install -Dm644 pdsettings-Info.plist "$helper/Info.plist"
    install -Dm755 settings-service "$helper/XPCServices/org.puredarwin.settings.system.xpc/Contents/MacOS/org.puredarwin.settings.system"
    install -Dm644 service-Info.bplist "$helper/XPCServices/org.puredarwin.settings.system.xpc/Contents/Info.plist"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin Settings";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
