# pdiris.nix - pdirisdec, the daemon behind VideoToolbox's socket for PDQcomIris, and pdiristest
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{
  stdenv,
  lib,
  darwinCrossToolchain,
  nativeLd,
  libSystem,
  appleSdk,
  iokit,
  corefoundation,
  targetTriple ? "arm64-apple-darwin20.4",
  ...
}:

stdenv.mkDerivation {
  pname = "puredarwin-pdiris";
  version = "0.1";

  dontUnpack = true;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -I${../../../src/Kernel/Extensions/Media/PDQcomIris} -I${../../../src/Tools/iris} \
      -I${../../../src/Frameworks/VideoToolbox} -I${corefoundation}/include \
      -F${iokit}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${../../../src/Tools/iris/pdiristest.c} -o pdiristest -framework IOKit -lCoreFoundation -lSystem
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -I${../../../src/Kernel/Extensions/Media/PDQcomIris} -I${../../../src/Tools/iris} \
      -I${../../../src/Frameworks/VideoToolbox} \
      -F${iokit}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${../../../src/Tools/pdirisdec/pdirisdec.c} -o pdirisdec -framework IOKit -lCoreFoundation -lSystem
    runHook postBuild
  '';

  installPhase = ''
    install -Dm755 pdiristest $out/usr/sbin/pdiristest
    install -Dm755 pdirisdec $out/usr/sbin/pdirisdec
    install -Dm644 ${../../../src/Tools/pdirisdec/org.puredarwin.pdirisdec.plist} \
      $out/System/Library/LaunchDaemons/org.puredarwin.pdirisdec.plist
    mkdir -p $out/usr/local/share/pdiristest
    cp ${../../../src/Tools/iris/clips}/*.pdclip $out/usr/local/share/pdiristest/
  '';

  dontFixup = true;

  meta = with lib; {
    description = "PDQcomIris video decoder daemon and tests";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
