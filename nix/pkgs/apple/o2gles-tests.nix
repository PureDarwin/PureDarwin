# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, darwinCrossToolchain
, nativeLd
, appleSdk
, libSystem
, libobjc
, corefoundation
, foundation
, coregraphics
, coretext
, onyx2d
, dejavu_fonts
, inter
, src
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# Onyx2D drawing checked against its own reference rasteriser
stdenv.mkDerivation {
  pname = "puredarwin-o2gles-tests";
  version = "0.1";

  inherit src;
  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    mkdir -p cf-headers
    ln -s ${corefoundation}/include cf-headers/CoreFoundation

    $CC -isysroot $SDK -mmacosx-version-min=26.5 -O1 -Wall -Wno-deprecated-declarations -fblocks \
      -Icf-headers -I${corefoundation}/include -I${libSystem}/usr/include -I${coregraphics}/usr/include \
      -I${coretext}/usr/include -I${onyx2d}/usr/include -I${foundation}/usr/include -I${libobjc}/usr/include -x objective-c -c $src/o2test.c -o o2test.o
    $CC -isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      o2test.o ${coregraphics}/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics \
      ${coretext}/System/Library/Frameworks/CoreText.framework/Versions/A/CoreText \
      -lCoreFoundation -lSystem -o o2test
    $CC -isysroot $SDK -mmacosx-version-min=26.5 -O1 -Wall -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -L${libSystem}/usr/lib -I${libSystem}/usr/include \
      $src/dmabuf-spike.c -lSystem -o dmabuf-spike
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/local/libexec/o2tests
    install -m755 o2test dmabuf-spike $out/usr/local/libexec/o2tests/
    install -m644 ${dejavu_fonts}/share/fonts/truetype/DejaVuSans.ttf ${inter}/share/fonts/truetype/InterVariable.ttf \
      $out/usr/local/libexec/o2tests/
    runHook postInstall
  '';

  dontFixup = true;
}
