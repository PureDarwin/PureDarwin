# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, appleSdk
, libSystem
, libobjc
, corefoundation
, foundation
, coreservices
, iokit
, coregraphics
, coretext
, onyx2d
, quartzcore
, corevideo
, iosurface
, audiotoolbox
, appFrameworks
, javascriptcore
, ldid
, src
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# the Firefox framework tests: one program per framework area, run once at boot by a launch daemon
stdenv.mkDerivation {
  pname = "puredarwin-frameworks-ff-tests";
  version = "0.1";

  inherit src;
  nativeBuildInputs = [ ldid ];
  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    FW=System/Library/Frameworks
    mkdir -p inc cf-headers
    ln -s ${corefoundation}/include cf-headers/CoreFoundation
    ln -s ${appFrameworks}/$FW/CoreMedia.framework/Headers inc/CoreMedia

    CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -O1 -Wall -Wno-deprecated-declarations -fblocks -fobjc-exceptions -fno-objc-arc \
      -Iinc -Icf-headers -I${libSystem}/usr/include -I${libobjc}/usr/include -I${foundation}/usr/include \
      -I${coreservices}/usr/include -I${coregraphics}/usr/include -I${onyx2d}/usr/include -I${quartzcore}/usr/include \
      -I${corevideo}/usr/include -I${audiotoolbox}/usr/include -I$src"
    LDFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -L${libobjc}/usr/lib \
      -L${foundation}/usr/lib -F${iokit}/System/Library/Frameworks"
    # re-exported and linked frameworks, found by install name
    for m in ${coregraphics}:CoreGraphics ${coretext}:CoreText ${appFrameworks}:ImageIO ${appFrameworks}:ColorSync ${corevideo}:CoreVideo ${appFrameworks}:CoreMedia \
        ${audiotoolbox}:CoreAudio ${audiotoolbox}:AudioToolbox ${iosurface}:IOSurface ${coreservices}:CoreServices; do
      n=''${m##*:}; LDFLAGS="$LDFLAGS -Wl,-dylib_file,/System/Library/Frameworks/$n.framework/Versions/A/$n:''${m%%:*}/System/Library/Frameworks/$n.framework/Versions/A/$n"
    done
    fw() { echo "$1/$FW/$2.framework/Versions/A/$2"; }

    $CC $CFLAGS -c $src/cs_test.c -o cs_test.o
    $CC $LDFLAGS cs_test.o $(fw ${coreservices} CoreServices) -lCoreFoundation -lSystem -o cs_test
    $CC $CFLAGS -x objective-c -c $src/as_test.c -o as_test.o
    $CC $LDFLAGS as_test.o $(fw ${appFrameworks} ApplicationServices) -lCoreFoundation -lobjc -lSystem -o as_test
    $CC $CFLAGS -c $src/iokit_test.c -o iokit_test.o
    $CC $LDFLAGS iokit_test.o -framework IOKit -lCoreFoundation -lSystem -o iokit_test
    $CC $CFLAGS -c $src/hid_test.c -o hid_test.o
    $CC $LDFLAGS hid_test.o -framework IOKit -lCoreFoundation -lSystem -o hid_test
    # IOHIDResource makes HID devices only for a process holding a HID device entitlement
    ldid -S$src/hid_test.entitlements hid_test
    $CC $CFLAGS -c $src/media_test.c -o media_test.o
    $CC $LDFLAGS media_test.o $(fw ${appFrameworks} CoreMedia) $(fw ${appFrameworks} VideoToolbox) $(fw ${corevideo} CoreVideo) \
      $(fw ${coregraphics} CoreGraphics) -lCoreFoundation -lSystem -o media_test
    $CC $CFLAGS -x objective-c -c $src/objc_test.m -o objc_test.o
    $CC $LDFLAGS objc_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o objc_test
    # CoreFoundation first, so the literals' isa binds from it the way Firefox's does
    $CC $CFLAGS -x objective-c -c $src/ffsyms_test.m -o ffsyms_test.o
    $CC $LDFLAGS ffsyms_test.o -lCoreFoundation -lFoundation -lobjc -lSystem -o ffsyms_test
    $CC $CFLAGS -c $src/misc_test.c -o misc_test.o
    $CC $LDFLAGS misc_test.o -lCoreFoundation -lSystem -o misc_test
    $CC $CFLAGS -c $src/audio_test.c -o audio_test.o
    $CC $LDFLAGS audio_test.o $(fw ${audiotoolbox} AudioToolbox) $(fw ${audiotoolbox} CoreAudio) -lCoreFoundation -lSystem -o audio_test
    $CC $CFLAGS -c $src/tokenizer_test.c -o tokenizer_test.o
    $CC $LDFLAGS tokenizer_test.o -lCoreFoundation -lSystem -o tokenizer_test
    $CC $CFLAGS -c $src/music_test.c -o music_test.o
    $CC $LDFLAGS music_test.o $(fw ${audiotoolbox} AudioToolbox) $(fw ${audiotoolbox} CoreAudio) -lCoreFoundation -lSystem -o music_test
    $CC $CFLAGS -c $src/ae_test.c -o ae_test.o
    $CC $LDFLAGS ae_test.o $(fw ${coreservices} CoreServices) -lCoreFoundation -lSystem -o ae_test
    $CC $CFLAGS -c $src/shape_test.c -o shape_test.o
    $CC $LDFLAGS shape_test.o $(fw ${appFrameworks} ApplicationServices) -lCoreFoundation -lSystem -o shape_test
    $CC $CFLAGS -c $src/gradient_test.c -o gradient_test.o
    $CC $LDFLAGS gradient_test.o $(fw ${coregraphics} CoreGraphics) -lCoreFoundation -lSystem -o gradient_test
    $CC $CFLAGS -c $src/bitmap_test.c -o bitmap_test.o
    $CC $LDFLAGS bitmap_test.o $(fw ${coregraphics} CoreGraphics) -lCoreFoundation -lSystem -o bitmap_test
    $CC $CFLAGS -I${coretext}/usr/include -c $src/glyph_test.c -o glyph_test.o
    $CC $LDFLAGS glyph_test.o $(fw ${coregraphics} CoreGraphics) $(fw ${coretext} CoreText) -lCoreFoundation -lSystem -o glyph_test
    $CC $CFLAGS -c $src/vscode_test.c -o vscode_test.o
    $CC $LDFLAGS vscode_test.o -lCoreFoundation -lobjc -lSystem -o vscode_test
    $CC $CFLAGS -c $src/hitheme_test.c -o hitheme_test.o
    $CC $LDFLAGS hitheme_test.o $(fw ${coregraphics} CoreGraphics) -lCoreFoundation -lSystem -o hitheme_test
    $CC $CFLAGS -x objective-c -c $src/fnd_test.m -o fnd_test.o
    $CC $LDFLAGS fnd_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o fnd_test
    $CC $CFLAGS -x objective-c -c $src/fnddoc_test.m -o fnddoc_test.o
    $CC $LDFLAGS fnddoc_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o fnddoc_test
    $CC $CFLAGS -x objective-c -c $src/bonjour_test.m -o bonjour_test.o
    $CC $LDFLAGS bonjour_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o bonjour_test
    $CC $CFLAGS -x objective-c -c $src/types_test.m -o types_test.o
    $CC $LDFLAGS types_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o types_test
    $CC $CFLAGS -x objective-c -c $src/url_test.m -o url_test.o
    $CC $LDFLAGS url_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o url_test
    $CC $CFLAGS -I${coreservices}/usr/include -c $src/open_items_test.c -o open_items_test.o
    $CC $LDFLAGS open_items_test.o $(fw ${coreservices} CoreServices) -lCoreFoundation -lSystem -o open_items_test
    $CC $CFLAGS -x objective-c -c $src/invocation_test.m -o invocation_test.o
    $CC $LDFLAGS invocation_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o invocation_test
    $CC $CFLAGS -x objective-c -c $src/capi_test.m -o capi_test.o
    $CC $LDFLAGS capi_test.o -lFoundation -lCoreFoundation -lobjc -lSystem -o capi_test
    $CC $CFLAGS -c $src/jrs_test.c -o jrs_test.o
    $CC $LDFLAGS jrs_test.o -lCoreFoundation -lSystem -o jrs_test
    $CC $CFLAGS -c $src/fscat_test.c -o fscat_test.o
    $CC $LDFLAGS fscat_test.o -lCoreFoundation -lSystem -o fscat_test
    $CC $CFLAGS -F${javascriptcore}/$FW -c $src/jsc_test.c -o jsc_test.o
    $CC $LDFLAGS jsc_test.o $(fw ${javascriptcore} JavaScriptCore) -lCoreFoundation -lSystem -o jsc_test
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/local/libexec/fwtests $out/System/Library/LaunchDaemons
    install -m755 *_test $src/run.sh $out/usr/local/libexec/fwtests/
    install -m644 $src/jsc_test.expected $out/usr/local/libexec/fwtests/
    install -m644 $src/org.puredarwin.fwtests.plist $out/System/Library/LaunchDaemons/
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Tests for the frameworks the official Firefox build links";
    platforms = lib.platforms.unix;
  };
}
