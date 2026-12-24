# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, appleSdk
, libSystem
, libsandbox
, libobjc
, libcxxabiDylib
, corefoundation
, foundation
, security
, coregraphics
, onyx2d
, coretext
, quartzcore
, applicationservices
, coreservices
, windowserver
, appkit
, openglFramework
, mesaHeaders
, corevideo
, audiotoolbox
, libz
, zlibHeaders
, vulkanHeaders
, libvaHeaders
, bzip2
# the Swift halves of Network and StoreKit, and the Swift dylibs they link
, swiftAppObjects
, swiftRuntime
, swiftSupplemental
, swiftFoundation
, swiftFoundationOverlay
# the framework source directories by name, e.g. CoreMedia = ./src/Frameworks/CoreMedia
, srcs
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# frameworks Xcode-built apps link for services this system does not run (Game Center, notifications,
# screen capture), with CoreMedia time values, type identifiers, ImageIO over CoreGraphics and ModelIO
let
  frameworks = [ "CoreMedia" "UniformTypeIdentifiers" "ImageIO" "UserNotifications" "ScreenCaptureKit" "GameKit" "ModelIO"
    "VideoToolbox" "AVFoundation" "MediaPlayer" "CoreMIDI" "AuthenticationServices" "LocalAuthentication" "CoreLocation"
    "Vision" "ServiceManagement" "IOBluetooth" "Accessibility" "AddressBook" "GSS" "ColorSync" "WebKit"
    "GameController" "ForceFeedback" "OpenAL" "CoreHaptics" "Accelerate" "AVFAudio" "CoreBluetooth" "CoreImage" "CoreMediaIO" "CoreML"
    "CoreWLAN" "CryptoTokenKit" "MediaAccessibility" "ImageCaptureCore" "Network" "OpenDirectory" "SafariServices" "SecurityInterface" "QuickLookUI"
    "StoreKit" "PCSC" "JavaRuntimeSupport" "ExceptionHandling" "OSAKit" "LocalAuthenticationEmbeddedUI" "CoreSpotlight" "Intents" "Photos" "QTKit" "GLKit" "CloudKit"
    "Contacts" "AGL" "EventKit" "NetworkExtension" "FinderSync" "MetricKit" "Speech" "CallKit" "ScriptingBridge" "AVKit" "PDFKit" "SpriteKit" "WidgetKit"
    "SecurityFoundation" "MediaToolbox" ];
  # the frameworks that import or link AppKit, built in a second derivation over the rest, so that a change to AppKit
  # rebuilds only these and what links them, and packages that need none of them can take core alone
  appkitFrameworks = [ "GameKit" "MediaPlayer" "WebKit" "AVKit" "PDFKit" "SpriteKit" "SecurityInterface" "LocalAuthenticationEmbeddedUI" ];
  coreFrameworks = lib.filter (f: !(lib.elem f appkitFrameworks)) frameworks;
  build = withAppKit: stdenv.mkDerivation {
  pname = if withAppKit then "puredarwin-app-frameworks" else "puredarwin-app-frameworks-core";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk

    # each framework's headers under its own name, the way #import <Name/Header.h> finds them
    mkdir -p include
    ${lib.concatMapStringsSep "\n" (f: ''
      mkdir -p include/${f}
      cp ${srcs.${f}}/*.h include/${f}/ 2>/dev/null || true
      rm -f include/${f}/MDLPrivate.h include/${f}/AVMetadataPrivate.h include/${f}/USDCrate.h include/${f}/pdvideod_proto.h include/${f}/vt_h264_parse.h include/${f}/vt_hwdec.h
    '') frameworks}

    CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -O2 -Wall -Wno-deprecated-declarations \
      -fno-objc-arc -fobjc-exceptions -fblocks -D_DARWIN_C_SOURCE \
      -Iinclude -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
      -I${foundation}/usr/include -I${onyx2d}/usr/include -I${coretext}/usr/include \
      -I${quartzcore}/usr/include -I${applicationservices}/usr/include \
      -I${coregraphics}/usr/include -I${coreservices}/usr/include -I${windowserver}/usr/include \
      -I${mesaHeaders}/usr/include -I${corevideo}/usr/include -I${audiotoolbox}/usr/include \
      ${lib.optionalString withAppKit "-F${appkit}/System/Library/Frameworks "}-F${openglFramework}/System/Library/Frameworks"
    LDFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -dynamiclib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib \
      -L${coregraphics}/usr/lib ${lib.optionalString withAppKit "-L${appkit}/usr/lib "}-L${corevideo}/usr/lib -L${quartzcore}/usr/lib \
      -L${coreservices}/usr/lib -L${coretext}/usr/lib -L${audiotoolbox}/usr/lib -L. \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -compatibility_version 1 -current_version 1"
    echo "// re-exports only" > empty.c
    $CC $CFLAGS -c empty.c -o empty.o
    # the Swift objects name their runtime dylibs by autolink, found here
    SWIFTLIBS="-L${swiftRuntime}/usr/lib/swift -L${swiftSupplemental}/usr/lib/swift -L${swiftFoundation}/usr/lib/swift -L${swiftFoundationOverlay}/usr/lib/swift -F${swiftFoundationOverlay}/System/Library/Frameworks"
    fw() {
      echo "-install_name /System/Library/Frameworks/$1.framework/Versions/A/$1"
      # apps record these two as newer than 1
      case $1 in
        CoreImage) echo "-compatibility_version 1.0.1 -current_version 1.0.1" ;;
        SafariServices) echo "-compatibility_version 535 -current_version 535" ;;
      esac
    }

    ${lib.optionalString (!withAppKit) ''
    $CC $CFLAGS -c ${srcs.CoreMedia}/CMTime.c -o CMTime.o
    $CC $CFLAGS -c ${srcs.CoreMedia}/CMSampleBuffer.c -o CMSampleBuffer.o
    $CC $LDFLAGS $(fw CoreMedia) CMTime.o CMSampleBuffer.o -lCoreVideo -lCoreFoundation -lSystem -o CoreMedia

    $CC $CFLAGS -x objective-c -c ${srcs.UniformTypeIdentifiers}/UTType.m -o UTType.o
    $CC $LDFLAGS $(fw UniformTypeIdentifiers) UTType.o -lFoundation -lCoreFoundation -lobjc -lSystem -o UniformTypeIdentifiers

    $CC $CFLAGS -c ${srcs.ImageIO}/ImageIOKeys.c -o ImageIOKeys.o
    $CC $CFLAGS -c ${srcs.ImageIO}/ImageIOMetadata.c -o ImageIOMetadata.o
    $CC $CFLAGS -c ${srcs.ImageIO}/ImageIOSource.c -o ImageIOSource.o
    $CC $LDFLAGS $(fw ImageIO) \
      -Wl,-reexport_library,${coregraphics}/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics \
      ImageIOKeys.o ImageIOMetadata.o ImageIOSource.o -lCoreFoundation -lSystem -o ImageIO

    # UserNotifications loads Intents and CoreSpotlight loads UniformTypeIdentifiers, as on macOS: modules look up
    # INPerson and UTTypeContact in the flat namespace and find them only when something has loaded them
    $CC $CFLAGS -x objective-c -c ${srcs.Intents}/Intents.m -o Intents.o
    $CC $LDFLAGS $(fw Intents) Intents.o -lFoundation -lCoreFoundation -lobjc -lSystem -o Intents
    $CC $CFLAGS -x objective-c -c ${srcs.CoreSpotlight}/CoreSpotlight.m -o CoreSpotlight.o
    $CC $LDFLAGS $(fw CoreSpotlight) CoreSpotlight.o UniformTypeIdentifiers -lFoundation -lCoreFoundation -lobjc -lSystem -o CoreSpotlight
    $CC $CFLAGS -x objective-c -c ${srcs.UserNotifications}/UserNotifications.m -o UserNotifications.o
    $CC $LDFLAGS $(fw UserNotifications) UserNotifications.o Intents -lFoundation -lCoreFoundation -lobjc -lSystem -o UserNotifications

    # CoreMedia's CMTime comes from the framework just built
    ln -s CoreMedia libCoreMedia.dylib
    $CC $CFLAGS -x objective-c -c ${srcs.ScreenCaptureKit}/ScreenCaptureKit.m -o ScreenCaptureKit.o
    $CC $LDFLAGS $(fw ScreenCaptureKit) ScreenCaptureKit.o -lCoreMedia -lCoreGraphics -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o ScreenCaptureKit

    # ModelIO: USD crate files read by USDCrate.c, the asset and mesh classes over them
    $CC $CFLAGS -c ${srcs.ModelIO}/USDCrate.c -o USDCrate.o
    $CC $CFLAGS -x objective-c -I${srcs.ModelIO} -c ${srcs.ModelIO}/MDLMesh.m -o MDLMesh.o
    $CC $CFLAGS -x objective-c -I${srcs.ModelIO} -c ${srcs.ModelIO}/MDLAsset.m -o MDLAsset.o
    $CC $LDFLAGS $(fw ModelIO) USDCrate.o MDLMesh.o MDLAsset.o -lCoreGraphics -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o ModelIO


    # VideoToolbox finds no codecs, AVFoundation no cameras, voices or demuxers, its microphones are the HAL input devices
    $CC $CFLAGS -c ${srcs.VideoToolbox}/VideoToolbox.c -o VideoToolbox.o
    $CC $CFLAGS -I${libvaHeaders}/include -c ${srcs.VideoToolbox}/vt_vaapi.c -o vt_vaapi.o
    $CC $CFLAGS -I${vulkanHeaders}/include -c ${srcs.VideoToolbox}/vt_vulkan.c -o vt_vulkan.o
    $CC $LDFLAGS $(fw VideoToolbox) VideoToolbox.o vt_vaapi.o vt_vulkan.o -lCoreMedia -lCoreVideo -lCoreGraphics -lCoreFoundation -lSystem -o VideoToolbox
    # CoreMediaIO: the cameras PDUSBVideo drives, with the kext's JPEG table helper for the frames it hands up
    $CC $CFLAGS -c ${srcs.CoreMediaIO}/CoreMediaIO.c -o CoreMediaIO.o
    $CC $CFLAGS -c ${srcs.PDUSBVideo}/UVCCore.c -o UVCCore.o
    $CC $LDFLAGS $(fw CoreMediaIO) CoreMediaIO.o UVCCore.o -lCoreFoundation -lSystem -o CoreMediaIO
    ln -s CoreMediaIO libCoreMediaIO.dylib
    $CC $CFLAGS -x objective-c -c ${srcs.AVFoundation}/AVFoundation.m -o AVFoundation.o
    $CC $CFLAGS -x objective-c -c ${srcs.AVFoundation}/AVMetadata.m -o AVMetadata.o
    $CC $CFLAGS -c ${srcs.AVFoundation}/AVCaptureConvert.c -o AVCaptureConvert.o
    # linked to VideoToolbox as on macOS, modules look its symbols up by name once AVFoundation is loaded
    $CC $LDFLAGS $(fw AVFoundation) AVFoundation.o AVMetadata.o AVCaptureConvert.o VideoToolbox -lCoreMediaIO -lQuartzCore -lCoreMedia -lCoreVideo -lCoreGraphics -lCoreAudio -lFoundation \
      -lCoreFoundation -lobjc -lSystem -o AVFoundation
    # GSS: no security mechanisms, ColorSync: display UUIDs, WebKit: views that load nothing
    $CC $CFLAGS -c ${srcs.GSS}/GSS.c -o GSS.o
    $CC $LDFLAGS $(fw GSS) GSS.o -lSystem -o GSS
    $CC $CFLAGS -c ${srcs.ColorSync}/ColorSync.c -o ColorSync.o
    $CC $LDFLAGS $(fw ColorSync) ColorSync.o -lCoreGraphics -lCoreFoundation -lSystem -o ColorSync
    # game controllers that never connect, no force feedback devices, haptics that never play
    $CC $CFLAGS -c ${srcs.ForceFeedback}/ForceFeedback.c -o ForceFeedback.o
    $CC $LDFLAGS $(fw ForceFeedback) ForceFeedback.o -lSystem -o ForceFeedback
    # Carbon OpenGL that never finds a pixel format
    $CC $CFLAGS -c ${srcs.AGL}/AGL.c -o AGL.o
    $CC $LDFLAGS $(fw AGL) AGL.o -lSystem -o AGL
    # OpenAL with no devices to open
    $CC $CFLAGS -c ${srcs.OpenAL}/OpenAL.c -o OpenAL.o
    $CC $LDFLAGS $(fw OpenAL) OpenAL.o -lSystem -o OpenAL
    # calendars the system does not keep, no access is granted
    $CC $CFLAGS -x objective-c -c ${srcs.EventKit}/EventKit.m -o EventKit.o
    $CC $LDFLAGS $(fw EventKit) EventKit.o -lCoreGraphics -lFoundation -lCoreFoundation -lobjc -lSystem -o EventKit
    $CC $CFLAGS -c ${srcs.CoreMIDI}/CoreMIDI.c -o CoreMIDI.o
    $CC $LDFLAGS $(fw CoreMIDI) CoreMIDI.o -lCoreFoundation -lSystem -o CoreMIDI
    ${lib.concatMapStringsSep "\n" (f: ''
      $CC $CFLAGS -x objective-c -c ${srcs.${f}}/${f}.m -o ${f}.o
      $CC $LDFLAGS $(fw ${f}) ${f}.o -lFoundation -lCoreFoundation -lobjc -lSystem -o ${f}
    '') [ "AuthenticationServices" "LocalAuthentication" "CoreLocation" "Vision" "IOBluetooth" "GameController" "CoreHaptics" "CloudKit"
      "Contacts" "NetworkExtension" "FinderSync" "MetricKit" "Speech" "CallKit" "ScriptingBridge" ]}
    ${lib.concatMapStringsSep "\n" (f: ''
      $CC $CFLAGS -c ${srcs.${f}}/${f}.c -o ${f}.o
      $CC $LDFLAGS $(fw ${f}) ${f}.o -lCoreFoundation -lSystem -o ${f}
    '') [ "PCSC" ]}
    # Java AWT's drawing and font helpers, over CoreGraphics and CoreText
    $CC $CFLAGS -x objective-c -c ${srcs.JavaRuntimeSupport}/JavaRuntimeSupport.m -o JavaRuntimeSupport.o
    $CC $LDFLAGS $(fw JavaRuntimeSupport) JavaRuntimeSupport.o -lCoreGraphics -lCoreText -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o JavaRuntimeSupport
    # AddressBook: the C calls, and the ABAddressBook class over an empty store
    $CC $CFLAGS -c ${srcs.AddressBook}/AddressBook.c -o AddressBook.o
    $CC $CFLAGS -x objective-c -c ${srcs.AddressBook}/ABAddressBook.m -o ABAddressBook.o
    $CC $LDFLAGS $(fw AddressBook) AddressBook.o ABAddressBook.o -lFoundation -lCoreFoundation -lobjc -lSystem -o AddressBook
    # these two also carry ObjC classes
    $CC $CFLAGS -c ${srcs.ServiceManagement}/ServiceManagement.c -o ServiceManagement.o
    $CC $CFLAGS -x objective-c -c ${srcs.ServiceManagement}/SMAppService.m -o SMAppService.o
    $CC $LDFLAGS $(fw ServiceManagement) ServiceManagement.o SMAppService.o -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o ServiceManagement
    $CC $CFLAGS -c ${srcs.Accessibility}/Accessibility.c -o Accessibility.o
    $CC $CFLAGS -x objective-c -c ${srcs.Accessibility}/AXCustomContent.m -o AXCustomContent.o
    $CC $LDFLAGS $(fw Accessibility) Accessibility.o AXCustomContent.o -lFoundation -lCoreFoundation -lobjc -lSystem -o Accessibility

    # ApplicationServices: HIServices and PrintCore here, the rest re-exported from their frameworks, ColorSync
    # too as on macOS, winit looks CGDisplayCreateUUIDFromDisplayID up through ApplicationServices
    $CC $CFLAGS -c ${srcs.HIServices}/HIServices.c -o HIServices.o
    $CC $CFLAGS -x objective-c -c ${srcs.HIServices}/PrintCore.c -o PrintCore.o
    $CC $CFLAGS -c ${srcs.HIServices}/AXUIElement.c -o AXUIElement.o
    $CC $CFLAGS -c ${srcs.HIServices}/HIShape.c -o HIShape.o
    $CC $LDFLAGS $(fw ApplicationServices) HIServices.o PrintCore.o AXUIElement.o HIShape.o \
      -Wl,-reexport_library,${coregraphics}/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics \
      -Wl,-reexport_library,${coretext}/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText \
      -Wl,-reexport_library,ImageIO -Wl,-reexport_library,ColorSync \
      ${coreservices}/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices \
      -lCoreFoundation -lobjc -lSystem -o ApplicationServices

    $CC $CFLAGS -F${security}/System/Library/Frameworks -c ${srcs.Network}/Network.m -o Network.o
    $CC $LDFLAGS $(fw Network) Network.o -F${security}/System/Library/Frameworks \
      ${swiftAppObjects}/lib/Network.o $SWIFTLIBS -framework Security -lFoundation -lCoreFoundation -lobjc -lSystem -o Network

    # what every Unity player links: authorization objects over Security, taps on audio that never plays
    $CC $CFLAGS -x objective-c -F${security}/System/Library/Frameworks -c ${srcs.SecurityFoundation}/SecurityFoundation.m -o SecurityFoundation.o
    $CC $LDFLAGS $(fw SecurityFoundation) SecurityFoundation.o -F${security}/System/Library/Frameworks \
      -framework Security -lFoundation -lCoreFoundation -lobjc -lSystem -o SecurityFoundation
    $CC $CFLAGS -c ${srcs.MediaToolbox}/MediaToolbox.c -o MediaToolbox.o
    $CC $LDFLAGS $(fw MediaToolbox) MediaToolbox.o -lCoreMedia -lCoreFoundation -lSystem -o MediaToolbox

    # frameworks Chromium-based apps link: vDSP in C, and services with no backend here (speech, Bluetooth LE, Wi-Fi,
    # smart cards, directory nodes, the store, ML models), CoreImage over QuartzCore's CIImage
    $CC $CFLAGS -O3 -c ${srcs.Accelerate}/Accelerate.c -o Accelerate.o
    $CC $LDFLAGS $(fw Accelerate) Accelerate.o -lSystem -o Accelerate
    ${lib.concatMapStringsSep "\n" (f: ''
      $CC $CFLAGS -x objective-c -c ${srcs.${f}}/${f}.m -o ${f}.o
      $CC $LDFLAGS $(fw ${f}) ${f}.o -lFoundation -lCoreFoundation -lobjc -lSystem -o ${f}
    '') [ "ImageCaptureCore" "CoreBluetooth" "CoreML" "CoreWLAN" "CryptoTokenKit" "OpenDirectory" "SafariServices" "QuickLookUI" "Photos" "ExceptionHandling" "OSAKit" "QTKit" "GLKit" ]}
    $CC $CFLAGS -x objective-c -c ${srcs.StoreKit}/StoreKit.m -o StoreKit.o
    $CC $LDFLAGS $(fw StoreKit) StoreKit.o ${swiftAppObjects}/lib/StoreKit.o $SWIFTLIBS -lFoundation -lCoreFoundation -lobjc -lSystem -o StoreKit
    # WidgetKit: Swift only
    $CC $LDFLAGS $(fw WidgetKit) ${swiftAppObjects}/lib/WidgetKit.o $SWIFTLIBS -lFoundation -lobjc -lSystem -o WidgetKit
    $CC $CFLAGS -c ${srcs.AVFAudio}/AVFAudio.m -o AVFAudio.o
    $CC $LDFLAGS $(fw AVFAudio) AVFAudio.o -Wl,-reexport_library,AVFoundation -lCoreFoundation -lSystem -o AVFAudio
    $CC $CFLAGS -x objective-c -c ${srcs.CoreImage}/CoreImage.m -o CoreImage.o
    $CC $LDFLAGS $(fw CoreImage) CoreImage.o \
      -Wl,-reexport_library,${quartzcore}/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore \
      -lFoundation -lCoreFoundation -lobjc -lSystem -o CoreImage
    $CC $CFLAGS -c ${srcs.MediaAccessibility}/MediaAccessibility.c -o MediaAccessibility.o
    $CC $LDFLAGS $(fw MediaAccessibility) MediaAccessibility.o -lCoreText -lCoreGraphics -lCoreFoundation -lSystem -o MediaAccessibility
    # umbrellas with nothing of their own
    # Quartz: the Quick Look generator calls, QuickLookUI's panel re-exported
    $CC $CFLAGS -c ${srcs.Quartz}/Quartz.c -o Quartz.o
    $CC $LDFLAGS $(fw Quartz) Quartz.o -Wl,-reexport_library,QuickLookUI -lCoreGraphics -lCoreFoundation -lSystem -o Quartz
    $CC $CFLAGS -x objective-c -c ${srcs.QuickLookThumbnailing}/QuickLookThumbnailing.m -o QuickLookThumbnailing.o
    $CC $LDFLAGS $(fw QuickLookThumbnailing) QuickLookThumbnailing.o -lFoundation -lCoreFoundation -lobjc -lSystem -o QuickLookThumbnailing
    $CC $CFLAGS -c ${srcs.SkyLight}/SkyLight.c -o SkyLight.o
    $CC $LDFLAGS -compatibility_version 64 -current_version 64 -install_name /System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/SkyLight SkyLight.o -lSystem -o SkyLight
    $CC $CFLAGS -c ${srcs.CoreAnalytics}/CoreAnalytics.c -o CoreAnalytics.o
    $CC $LDFLAGS -install_name /System/Library/PrivateFrameworks/CoreAnalytics.framework/Versions/A/CoreAnalytics CoreAnalytics.o -lSystem -o CoreAnalytics
    $CC $CFLAGS -x objective-c -c ${srcs.RecapPerformanceTesting}/RecapPerformanceTesting.m -o RecapPerformanceTesting.o
    $CC $LDFLAGS -install_name /System/Library/PrivateFrameworks/RecapPerformanceTesting.framework/Versions/A/RecapPerformanceTesting RecapPerformanceTesting.o -lFoundation -lobjc -lSystem -o RecapPerformanceTesting
    # TrustEvaluationAgent: linked by openssl, which calls nothing in it
    $CC $LDFLAGS -install_name /System/Library/PrivateFrameworks/TrustEvaluationAgent.framework/Versions/A/TrustEvaluationAgent empty.o -lSystem -o TrustEvaluationAgent
    # Power metrics with no samples, and bzip2.
    $CC $LDFLAGS -install_name /usr/lib/libpmenergy.dylib empty.o -lSystem -o libpmenergy.dylib
    $CC $LDFLAGS -install_name /usr/lib/libpmsample.dylib empty.o -lSystem -o libpmsample.dylib
    $CC $LDFLAGS -install_name /usr/lib/libbz2.1.0.dylib -compatibility_version 1 -current_version 1.0.8 \
      -Wl,-force_load,${bzip2}/lib/libbz2.a -lSystem -o libbz2.1.0.dylib

    # libraries apps link by path: a CUPS client with no server, and libbsm's calls from libSystem
    $CC $CFLAGS -I${zlibHeaders}/include -c ${srcs.libcompression}/compression.c -o compression.o
    $CC $LDFLAGS -install_name /usr/lib/libcompression.dylib compression.o -L${libz}/usr/lib -lz -lSystem -o libcompression.dylib
    $CC $CFLAGS -c ${srcs.libcups}/libcups.c -o libcups.o
    $CC $LDFLAGS -install_name /usr/lib/libcups.2.dylib -compatibility_version 3 -current_version 3 libcups.o -lSystem -o libcups.2.dylib
    $CC $LDFLAGS -install_name /usr/lib/libbsm.0.dylib empty.o -Wl,-reexport-lSystem -o libbsm.0.dylib
    # the C++ library from before libc++, over the same runtime, and libgcc's unwinder, which is libSystem's
    $CC $CFLAGS -x c++ -nostdinc++ -fno-exceptions -fno-rtti -c ${srcs.libstdcxx}/libstdcxx.cpp -o libstdcxx.o
    $CC $LDFLAGS -install_name /usr/lib/libstdc++.6.dylib -compatibility_version 7 -current_version 104.1 \
      libstdcxx.o -L${libcxxabiDylib}/usr/lib -Wl,-reexport-lc++abi -lSystem -o libstdc++.6.dylib
    $CC $LDFLAGS -install_name /usr/lib/libgcc_s.1.dylib -compatibility_version 1 -current_version 1 \
      empty.o -Wl,-reexport-lSystem -o libgcc_s.1.dylib
    ''}
    # the frameworks that import or link AppKit
    ${lib.optionalString withAppKit ''
    $CC $CFLAGS -x objective-c -c ${srcs.GameKit}/GameKit.m -o GameKit.o
    $CC $LDFLAGS $(fw GameKit) GameKit.o -lAppKit -lFoundation -lCoreFoundation -lobjc -lSystem -o GameKit
    $CC $CFLAGS -x objective-c -c ${srcs.MediaPlayer}/MediaPlayer.m -o MediaPlayer.o
    $CC $LDFLAGS $(fw MediaPlayer) MediaPlayer.o -lFoundation -lCoreFoundation -lobjc -lSystem -o MediaPlayer
    $CC $CFLAGS -x objective-c -c ${srcs.WebKit}/WebKit.m -o WebKit.o
    $CC $LDFLAGS $(fw WebKit) WebKit.o -lAppKit -lFoundation -lCoreFoundation -lobjc -lSystem -o WebKit
    # views with nothing to play, documents that cannot be opened, scenes that are not drawn
    ${lib.concatMapStringsSep "\n" (f: ''
      $CC $CFLAGS -x objective-c -c ${srcs.${f}}/${f}.m -o ${f}.o
      $CC $LDFLAGS $(fw ${f}) ${f}.o -lAppKit -lCoreGraphics -lFoundation -lCoreFoundation -lobjc -lSystem -o ${f}
    '') [ "AVKit" "PDFKit" "SpriteKit" ]}
    ${lib.concatMapStringsSep "\n" (f: ''
      $CC $CFLAGS -x objective-c -c ${srcs.${f}}/${f}.m -o ${f}.o
      $CC $LDFLAGS $(fw ${f}) ${f}.o -lAppKit -lFoundation -lCoreFoundation -lobjc -lSystem -o ${f}
    '') [ "SecurityInterface" "LocalAuthenticationEmbeddedUI" ]}
    ''}
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    ${lib.optionalString withAppKit ''
      cp -a ${core}/. $out/
      chmod -R u+w $out
    ''}
    for f in ${lib.concatStringsSep " " (if withAppKit then appkitFrameworks else coreFrameworks)}; do
      F=$out/System/Library/Frameworks/$f.framework
      install -Dm755 $f $F/Versions/A/$f
      mkdir -p $F/Versions/A/Headers $F/Versions/A/Resources
      cp include/$f/*.h $F/Versions/A/Headers/ 2>/dev/null || true
      cat > $F/Versions/A/Resources/Info.plist <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>$f</string>
	<key>CFBundleIdentifier</key>
	<string>com.apple.$f</string>
	<key>CFBundlePackageType</key>
	<string>FMWK</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0</string>
</dict>
</plist>
EOF
      ln -s A $F/Versions/Current
      ln -s Versions/Current/$f $F/$f
      ln -s Versions/Current/Headers $F/Headers
      ln -s Versions/Current/Resources $F/Resources
    done
    ${lib.optionalString (!withAppKit) ''
    # only the binary: the headers and Info.plist come with the applicationservices package
    F=$out/System/Library/Frameworks/ApplicationServices.framework
    install -Dm755 ApplicationServices $F/Versions/A/ApplicationServices
    ln -s A $F/Versions/Current
    ln -s Versions/Current/ApplicationServices $F/ApplicationServices
    install -Dm755 libcompression.dylib $out/usr/lib/libcompression.dylib
    install -Dm644 ${srcs.libcompression}/compression.h $out/usr/include/compression.h
    install -Dm755 libcups.2.dylib $out/usr/lib/libcups.2.dylib
    ln -s libcups.2.dylib $out/usr/lib/libcups.dylib
    install -Dm755 SkyLight $out/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/SkyLight
    ln -s A $out/System/Library/PrivateFrameworks/SkyLight.framework/Versions/Current
    ln -s Versions/Current/SkyLight $out/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight
    install -Dm755 CoreAnalytics $out/System/Library/PrivateFrameworks/CoreAnalytics.framework/Versions/A/CoreAnalytics
    ln -s A $out/System/Library/PrivateFrameworks/CoreAnalytics.framework/Versions/Current
    ln -s Versions/Current/CoreAnalytics $out/System/Library/PrivateFrameworks/CoreAnalytics.framework/CoreAnalytics
    install -Dm755 RecapPerformanceTesting $out/System/Library/PrivateFrameworks/RecapPerformanceTesting.framework/Versions/A/RecapPerformanceTesting
    ln -s A $out/System/Library/PrivateFrameworks/RecapPerformanceTesting.framework/Versions/Current
    ln -s Versions/Current/RecapPerformanceTesting $out/System/Library/PrivateFrameworks/RecapPerformanceTesting.framework/RecapPerformanceTesting
    install -Dm755 TrustEvaluationAgent $out/System/Library/PrivateFrameworks/TrustEvaluationAgent.framework/Versions/A/TrustEvaluationAgent
    ln -s A $out/System/Library/PrivateFrameworks/TrustEvaluationAgent.framework/Versions/Current
    ln -s Versions/Current/TrustEvaluationAgent $out/System/Library/PrivateFrameworks/TrustEvaluationAgent.framework/TrustEvaluationAgent
    for f in Quartz QuickLookThumbnailing; do
      install -Dm755 $f $out/System/Library/Frameworks/$f.framework/Versions/A/$f
      ln -s A $out/System/Library/Frameworks/$f.framework/Versions/Current
      ln -s Versions/Current/$f $out/System/Library/Frameworks/$f.framework/$f
    done
    install -Dm755 ${libsandbox}/usr/lib/libsandbox.1.dylib "$out/usr/lib/libsandbox.1.dylib"
    for l in libpmenergy libpmsample libbz2.1.0; do install -Dm755 $l.dylib $out/usr/lib/$l.dylib; done
    ln -s libbz2.1.0.dylib $out/usr/lib/libbz2.dylib
    install -Dm755 libbsm.0.dylib $out/usr/lib/libbsm.0.dylib
    install -Dm755 libstdc++.6.dylib libgcc_s.1.dylib -t $out/usr/lib
    ln -s libbsm.0.dylib $out/usr/lib/libbsm.dylib
    ''}
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    license = [ lib.licenses.mpl20 lib.licenses.bsd2 ];
    description = "CoreMedia, UniformTypeIdentifiers, ImageIO, UserNotifications, ScreenCaptureKit and GameKit for PureDarwin";
    platforms = lib.platforms.unix;
  };
  passthru = lib.optionalAttrs withAppKit { inherit core appkitFrameworks; };
  };
  core = build false;
in
build true
