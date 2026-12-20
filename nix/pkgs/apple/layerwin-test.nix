# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, corefoundation, foundation, libobjc, appkit, carbon, onyx2d, coretext, quartzcore
, corevideo, coregraphics, applicationservices, coreservices, windowserver, openglFramework, mesa, glu
, src ? ../../../src/Tests/layerwin
, targetTriple ? "x86_64-apple-darwin20.4" }:

# argon damage and present measurements
stdenv.mkDerivation {
  pname = "puredarwin-layerwin-test";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    for name in layerwin-gles layerwin-gl layerwin-sub layerwin-root; do
    $cc -isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -O1 \
      -x objective-c -fno-objc-arc -fblocks -Wall -Wno-deprecated-declarations -Wno-multichar \
      -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
      -I${foundation}/usr/include -I${onyx2d}/usr/include -I${coretext}/usr/include \
      -I${quartzcore}/usr/include -I${corevideo}/usr/include -I${applicationservices}/usr/include \
      -I${coregraphics}/usr/include -I${coreservices}/usr/include \
      -I${windowserver}/usr/include -I${mesa}/usr/include \
      -F${appkit}/System/Library/Frameworks -F${carbon}/System/Library/Frameworks \
      -F${coregraphics}/System/Library/Frameworks -F${openglFramework}/System/Library/Frameworks \
      -c $name.m -o $name.o
    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib \
      -L${foundation}/usr/lib -L${appkit}/usr/lib -L${coregraphics}/usr/lib \
      -F${appkit}/System/Library/Frameworks -F${carbon}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesa}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib \
      $name.o ${quartzcore}/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore ${openglFramework}/System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL -lAppKit -lCoreGraphics -lFoundation -lCoreFoundation -lobjc -lSystem -o $name
    done
    runHook postBuild
  '';

  installPhase = ''
    install -Dm755 layerwin-gles $out/usr/local/bin/layerwin-gles
    install -Dm755 layerwin-gl $out/usr/local/bin/layerwin-gl
    install -Dm755 layerwin-sub $out/usr/local/bin/layerwin-sub
    install -Dm755 layerwin-root $out/usr/local/bin/layerwin-root
  '';

  meta.platforms = lib.platforms.unix;
}
