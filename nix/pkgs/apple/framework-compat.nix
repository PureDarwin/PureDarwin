# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, appleSdk
, libSystem
, corefoundation
, libobjc
, foundation
  # the Swift Foundation module, libswiftFoundation is the Swift half of Foundation
, swiftFoundationOverlay
, swiftFoundation
, appkit
, coredata
, coregraphics
, swiftFrameworks
  # src/Libraries/FrameworkCompat, the few functions stock apps bind from these paths and PD's libraries lack
, compatSrc
, targetTriple ? "x86_64-apple-darwin20.4"
  # CoreFoundation and Foundation alone and without the Swift half, for a system with no desktop and no Swift runtime
, textSystem ? false
}:

# the framework paths Xcode-built apps link against, over PD's own libraries: CoreFoundation.framework/Versions/A re-exports libFoundation and libCoreFoundation (Foundation first, so its strong ___CFConstantStringClassReference wins over CF's weak placeholder),
# Foundation.framework/Versions/C also re-exports libswiftFoundation, as on macOS 14 where Foundation exports the Swift overlay symbols itself (Swift apps bind String bridging and the like to Foundation), and AppKit.framework/Versions/C is the same file as PD's (dyld matches by inode). Compatibility versions are unneeded, dyld enforces them only below macOS 10.14
stdenv.mkDerivation {
  pname = "puredarwin-framework-compat";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    echo "// re-exports only" > empty.c
    $CC -isysroot $SDK -mmacosx-version-min=26.5 -c empty.c -o empty.o
    $CC -isysroot $SDK -mmacosx-version-min=26.5 -O2 -c ${compatSrc}/CFLogTest.c -o CFLogTest.o
    $CC -isysroot $SDK -mmacosx-version-min=26.5 -O2 -c ${compatSrc}/NSIsNSString.c -o NSIsNSString.o
    $CC -fuse-ld=${nativeLd}/bin/ld -nostdlib -isysroot $SDK -mmacosx-version-min=26.5 \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib \
      -dynamiclib -install_name /System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation \
      -compatibility_version 150 -current_version 1338 \
      -Wl,-reexport_library,${foundation}/usr/lib/libFoundation.dylib \
      -Wl,-reexport_library,${corefoundation}/usr/lib/libCoreFoundation.dylib \
      CFLogTest.o NSIsNSString.o -L${libobjc}/usr/lib -lobjc -lSystem -o CoreFoundation
    $CC -fuse-ld=${nativeLd}/bin/ld -nostdlib -isysroot $SDK -mmacosx-version-min=26.5 \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib \
      -dynamiclib -install_name /System/Library/Frameworks/Foundation.framework/Versions/C/Foundation \
      -compatibility_version 300 -current_version 5026.5.4 \
      -Wl,-reexport_library,${foundation}/usr/lib/libFoundation.dylib ${lib.optionalString (!textSystem) ''
        -Wl,-reexport_library,${swiftFoundationOverlay}/usr/lib/swift/libswiftFoundation.dylib \
        -Wl,-dylib_file,/usr/lib/swift/libFoundationEssentials.dylib:${swiftFoundation}/usr/lib/swift/libFoundationEssentials.dylib ''}\
      empty.o -lSystem -o Foundation
  '' + lib.optionalString (!textSystem) ''
    $CC -fuse-ld=${nativeLd}/bin/ld -nostdlib -isysroot $SDK -mmacosx-version-min=26.5 \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib \
      -dynamiclib -install_name /System/Library/Frameworks/AppKit.framework/Versions/C/AppKit \
      -compatibility_version 45 -current_version 2685.60.111 \
      -Wl,-reexport_library,${appkit}/${appkit.linkFile or "System/Library/Frameworks/AppKit.framework/Versions/A/AppKit"} \
      -Wl,-reexport_library,${swiftFrameworks}/usr/lib/swift/libswiftAppKit.dylib \
      empty.o -lSystem -o AppKit
    $CC -fuse-ld=${nativeLd}/bin/ld -nostdlib -isysroot $SDK -mmacosx-version-min=26.5 \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib \
      -dynamiclib -install_name /System/Library/Frameworks/CoreData.framework/Versions/A/CoreData \
      -compatibility_version 1 -current_version 1400 \
      -Wl,-reexport_library,${coredata}/usr/lib/libCoreDataObjC.dylib \
      -Wl,-reexport_library,${swiftFrameworks}/usr/lib/swift/libswiftCoreData.dylib \
      empty.o -lSystem -o CoreData
    $CC -fuse-ld=${nativeLd}/bin/ld -nostdlib -isysroot $SDK -mmacosx-version-min=26.5 \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib \
      -dynamiclib -install_name /System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics \
      -compatibility_version 64 -current_version 1800 \
      -Wl,-reexport_library,${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib \
      -Wl,-reexport_library,${swiftFrameworks}/usr/lib/swift/libswiftCoreGraphics.dylib \
      empty.o -lSystem -o CoreGraphics
  '' + ''
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    F=$out/System/Library/Frameworks
    install -Dm755 CoreFoundation $F/CoreFoundation.framework/Versions/A/CoreFoundation
    install -Dm755 Foundation $F/Foundation.framework/Versions/C/Foundation
  '' + lib.optionalString (!textSystem) ''
    install -Dm755 AppKit $F/AppKit.framework/Versions/C/AppKit
    install -Dm755 CoreData $F/CoreData.framework/Versions/A/CoreData
    install -Dm755 CoreGraphics $F/CoreGraphics.framework/Versions/A/CoreGraphics
  '' + ''
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    license = [ lib.licenses.mpl20 lib.licenses.bsd2 ];
    description = "Apple framework install paths for Xcode-built apps over PureDarwin's Foundation, CoreFoundation and AppKit";
    platforms = lib.platforms.unix;
  };
}
