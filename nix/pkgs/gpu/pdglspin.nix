# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, mesa
, iokit
, corefoundation
, targetTriple ? "arm64-apple-darwin20.4"
}:

# a spinning gles2 triangle drawn by the gpu and copied into the console framebuffer each frame,
# with pdvkspin's pdfb for the framebuffer
stdenv.mkDerivation {
  pname = "puredarwin-pdglspin";
  version = "0.1";

  src = ../../../src/Userspace/Tests/pdglspin;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cp ${../../../src/Tools/pdvkspin/pdfb.c} pdfb.c
    cp ${../../../src/Tools/pdvkspin/pdfb.h} pdfb.h
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -O2 -Wall \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
      -fno-stack-protector -I${libSystem}/usr/include -I${mesa}/usr/include -I${corefoundation}/include -I. \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${mesa}/usr/lib \
      -L${corefoundation}/usr/lib -F${iokit}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      pdglspin.c pdfb.c -lEGL -lGLESv2 -framework IOKit -lCoreFoundation -lSystem -o pdglspin
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 pdglspin $out/usr/sbin/pdglspin
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Spinning GLES2 triangle on the GPU, presented by copying into the console framebuffer";
    # pdglspin.c is mit, pdfb.c (from pdvkspin) mpl 2.0 or bsd 2-clause
    license = [ licenses.mit licenses.bsd2 ];
    platforms = platforms.unix;
  };
}
