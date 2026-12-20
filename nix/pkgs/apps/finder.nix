# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, fetchurl, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, corefoundation, foundation, libobjc, appkit, onyx2d, coretext, quartzcore
, coregraphics, applicationservices, coreservices, windowserver, openglFramework, mesa
, librsvg, security

, src ? ../../../src/Userspace/Argon/Finder
, appinstallSrc ? ../../../src/Userspace/Argon/AppInstall
, targetTriple ? "x86_64-apple-darwin20.4" }:

stdenv.mkDerivation {
  pname = "puredarwin-finder";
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
    # the desktop picture settings and drawing the Dock uses, so all three agree
    cp ${../../../src/Userspace/Argon/Dock/PDDesktopPicture.h} PDDesktopPicture.h
    source ${../../lib/pcc.sh}
    # the install helper's client (asks an administrator, then has the root service copy into /Applications)
    cp ${appinstallSrc}/pdai.c ${appinstallSrc}/pdai.h .
    pcc $cc $common -fblocks -Wall -I. -I${libSystem}/usr/include -I${corefoundation}/include \
      -F${security}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
      -c pdai.c -o objs/pdai.o
    for f in main.m FinderView.m; do
      pcc $cc $common -x objective-c -fno-objc-arc -fblocks -Wall -Wno-deprecated-declarations \
        -I. \
        -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
        -I${foundation}/usr/include -I${onyx2d}/usr/include -I${coretext}/usr/include \
        -I${quartzcore}/usr/include -I${applicationservices}/usr/include \
        -I${coregraphics}/usr/include -I${coreservices}/usr/include \
        -I${windowserver}/usr/include -I${mesa}/usr/include \
        -F${appkit}/System/Library/Frameworks -F${openglFramework}/System/Library/Frameworks \
        -F${security}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
        -c "$f" -o "objs/$(basename "$f" .m).o"
    done
    pcc_wait

    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib \
      -L${foundation}/usr/lib -L${appkit}/usr/lib -L${onyx2d}/usr/lib \
      -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${coregraphics}/usr/lib \
      -L${windowserver}/usr/lib -F${security}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      objs/*.o \
      -lAppKit -lQuartzCore -lCoreText -lCoreGraphics -lOnyx2D -lWindowServer \
      -framework Security -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o Finder

    # grid icons are 64px and sidebar ones 16px, both rendered at twice that
    for svg in Resources/*.svg; do
      name=$(basename "$svg" .svg)
      ${librsvg}/bin/rsvg-convert -w 128 -h 128 "$svg" -o "png/$name.png"
      ${librsvg}/bin/rsvg-convert -w 32 -h 32 "$svg" -o "png/$name-small.png"
    done
    # the bundle icon Lookout, Finder and the About panel show, from the Dock's artwork
    ${librsvg}/bin/rsvg-convert -w 256 -h 256 Resources/files.svg -o AppIcon.png
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    app="$out/System/Library/CoreServices/Finder.app/Contents"
    install -Dm755 Finder "$app/MacOS/Finder"
    install -Dm644 Info.plist "$app/Info.plist"
    for l in *.lproj; do install -Dm644 -t "$app/Resources/$l" $l/*.strings; done
    install -Dm644 AppIcon.png "$app/Resources/AppIcon.png"
    install -Dm644 -t "$app/Resources" png/*.png
    install -Dm644 Resources/TRENTA-LICENSE "$app/Resources/TRENTA-LICENSE"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin Finder: browse folders and open apps";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
