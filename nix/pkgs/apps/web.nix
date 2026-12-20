# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# /Applications/Web.app, PureDarwin's minimal built-in browser: a GTK3 window around WebKitGTK
{ stdenv, lib, librsvg, pkg-config, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, webkitgtk, deps
, src ? ../../../src/Userspace/Argon/Web
, icon ? ../../../src/Userspace/Argon/Dock/Resources/web.svg
, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  depPcPaths = map lib.getDev deps;
in
stdenv.mkDerivation {
  pname = "puredarwin-web";
  version = "0.1";
  inherit src;
  nativeBuildInputs = [ pkg-config ];
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PKG_CONFIG_PATH="${lib.makeSearchPath "lib/pkgconfig" depPcPaths}:${lib.makeSearchPath "share/pkgconfig" depPcPaths}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    # webkit installs with prefix=/, so its headers and dylibs are named here, not through its .pc
    wk=${webkitgtk}/usr
    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2 \
      -Wall -Wno-deprecated-declarations -Qunused-arguments \
      -I${libSystem}/usr/include -I$wk/include/webkitgtk-4.1 \
      $(pkg-config --cflags gtk+-3.0 libsoup-3.0) \
      -c main.c -o main.o
    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L$wk/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      main.o -lwebkit2gtk-4.1 -ljavascriptcoregtk-4.1 \
      $(pkg-config --libs-only-L gtk+-3.0 libsoup-3.0) \
      -lgtk-3 -lgdk-3 -lpango-1.0 -lgio-2.0 -lgobject-2.0 -lglib-2.0 -lSystem \
      -o Web
    # the bundle icon, from the Dock's web tile artwork
    ${librsvg}/bin/rsvg-convert -w 256 -h 256 ${icon} -o AppIcon.png
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    app="$out/Applications/Web.app/Contents"
    install -Dm755 Web "$app/MacOS/Web"
    install -Dm644 Info.plist "$app/Info.plist"
    install -Dm644 Resources/start.html "$app/Resources/start.html"
    install -Dm644 AppIcon.png "$app/Resources/AppIcon.png"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin Web: the minimal built-in browser, on WebKitGTK";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
