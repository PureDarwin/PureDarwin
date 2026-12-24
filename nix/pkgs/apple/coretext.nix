# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
, libSystem
, libobjc
, corefoundation
, foundation
, onyx2d
, coregraphics
, freetype
, fontconfig
, harfbuzz
, fribidi
, icu
, libcxxDylib
, src
, appleSdk
}:

let
  installName = "/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText";
in
stdenv.mkDerivation {
  pname = "puredarwin-coretext";
  version = "0.1";

  inherit src;

  buildPhase = ''
    runHook preBuild

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    mkdir -p staged/CoreText cf-headers
    cp *.h staged/CoreText/
    rm -f staged/CoreText/CTInternal.h staged/CoreText/CTLayout.h
    ln -s ${corefoundation}/include cf-headers/CoreFoundation

    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    cflags="
      -isysroot $DARWIN_SDK_ROOT
      -mmacosx-version-min=26.5
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
      -fno-stack-protector
      -fobjc-exceptions -fblocks
      -Wno-deprecated-objc-isa-usage -Wno-objc-root-class
      -I$PWD/staged
      -I$PWD/cf-headers
      -I${libSystem}/usr/include
      -I${libobjc}/usr/include
      -I${corefoundation}/include
      -I${foundation}/usr/include
      -I${onyx2d}/usr/include
      -I${coregraphics}/usr/include
      -I${freetype}/include/freetype2
      -I${fontconfig}/include
      -I${harfbuzz}/include/harfbuzz
      -I${fribidi}/include/fribidi
      -I${icu}/include
      -DU_DISABLE_RENAMING=1
    "

    objs=""
    source ${../../lib/pcc.sh}
    for source in *.m; do
      object="''${source%.m}.o"
      echo "  CC $source"
      pcc $cc $cflags -c "$source" -o "$object"
      objs="$objs $object"
    done
    pcc_wait

    $cc \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib \
      -L${libobjc}/usr/lib \
      -L${corefoundation}/usr/lib \
      -L${foundation}/usr/lib \
      -L${onyx2d}/usr/lib \
      -L${coregraphics}/usr/lib \
      -L${freetype}/lib \
      -L${fontconfig}/lib \
      -L${icu}/usr/lib \
      -L${libcxxDylib}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylib_file,/usr/lib/libOnyx2D.dylib:${onyx2d}/usr/lib/libOnyx2D.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,${installName} \
      -compatibility_version 1 -current_version 1 \
      $objs \
      ${harfbuzz}/lib/libharfbuzz.a ${fribidi}/lib/libfribidi.a \
      -lfreetype -lfontconfig -licucore -lc++ \
      -lCoreGraphics -lOnyx2D -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o CoreText

    # the CoreText checks, run inside PureDarwin
    $cc $cflags -c tests/cttest.m -o cttest.o
    $cc -isysroot "$DARWIN_SDK_ROOT" -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib \
      -L${coregraphics}/usr/lib -L${onyx2d}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylib_file,/usr/lib/libOnyx2D.dylib:${onyx2d}/usr/lib/libOnyx2D.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      cttest.o CoreText -lCoreGraphics -lFoundation -lCoreFoundation -lobjc -lSystem -o cttest

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    frameworkDir="$out/System/Library/Frameworks/CoreText.framework"
    mkdir -p "$frameworkDir/Versions/A/Headers" "$frameworkDir/Versions/A/Resources"
    cp CoreText "$frameworkDir/Versions/A/CoreText"
    cp *.h "$frameworkDir/Versions/A/Headers/"
    rm -f "$frameworkDir/Versions/A/Headers/CTInternal.h" "$frameworkDir/Versions/A/Headers/CTLayout.h"
    cp Info.plist "$frameworkDir/Versions/A/Resources/"

    ln -s A "$frameworkDir/Versions/Current"
    ln -s Versions/Current/CoreText "$frameworkDir/CoreText"
    ln -s Versions/Current/Headers "$frameworkDir/Headers"
    ln -s Versions/Current/Resources "$frameworkDir/Resources"

    mkdir -p "$out/usr/bin"
    cp cttest "$out/usr/bin/cttest"
    mkdir -p "$out/usr/lib" "$out/usr/include"
    ln -s "../../System/Library/Frameworks/CoreText.framework/Versions/A/CoreText" \
      "$out/usr/lib/libCoreText.dylib"
    ln -s "../../System/Library/Frameworks/CoreText.framework/Versions/A/Headers" \
      "$out/usr/include/CoreText"

    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "CoreText over FreeType, HarfBuzz, fontconfig, FriBidi and ICU";
    platforms = platforms.unix;
  };
}
