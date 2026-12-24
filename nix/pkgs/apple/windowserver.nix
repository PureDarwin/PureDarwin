# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
, libSystem
, coregraphics
, corefoundation
, wayland
, xkbcommon
, libxcb
, libXau
, libXdmcp
, waylandProtocols
, waylandScanner
, src
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-windowserver";
  version = "0.1";

  inherit src;

  nativeBuildInputs = [ waylandScanner ];

  buildPhase = ''
    runHook preBuild

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    # Sources #import <WindowServer/X.h>, so stage the headers under that name.
    mkdir -p staged/WindowServer
    cp *.h staged/WindowServer/

    protocol=${waylandProtocols}/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
    wayland-scanner client-header "$protocol" xdg-shell-client-protocol.h
    wayland-scanner private-code "$protocol" xdg-shell-protocol.c

    alpha=${waylandProtocols}/share/wayland-protocols/staging/alpha-modifier/alpha-modifier-v1.xml
    wayland-scanner client-header "$alpha" alpha-modifier-v1-client-protocol.h
    wayland-scanner private-code "$alpha" alpha-modifier-v1-protocol.c

    # linux-dmabuf lets a window hand the compositor a GPU buffer instead of
    # copying a full surface through wl_shm every frame. Optional at runtime:
    # with no DRM device Mesa falls back to surfaceless swrast, which cannot
    # export dmabufs, and the shm path is used instead.
    dmabuf=${waylandProtocols}/share/wayland-protocols/stable/linux-dmabuf/linux-dmabuf-v1.xml
    wayland-scanner client-header "$dmabuf" linux-dmabuf-v1-client-protocol.h
    wayland-scanner private-code "$dmabuf" linux-dmabuf-protocol.c

    # wlr-layer-shell is not in wayland-protocols; the XML is vendored next to
    # the sources and is the same one neuswc implements.
    layer=wlr-layer-shell-unstable-v1.xml
    wayland-scanner client-header "$layer" wlr-layer-shell-unstable-v1-client-protocol.h
    wayland-scanner private-code "$layer" wlr-layer-shell-protocol.c

    # display modes are listed and switched through wlr-output-management, which neuswc implements
    outputs=wlr-output-management-unstable-v1.xml
    wayland-scanner client-header "$outputs" wlr-output-management-unstable-v1-client-protocol.h
    wayland-scanner private-code "$outputs" wlr-output-management-protocol.c

    # where the compositor put each window, neuswc's own protocol
    position=pd-window-position-v1.xml
    wayland-scanner client-header "$position" pd-window-position-v1-client-protocol.h
    wayland-scanner private-code "$position" pd-window-position-protocol.c

    # surfaces drawn by one process and shown in another's window (CAContext / CALayerHost), neuswc's own protocol
    host=pd-surface-host-v1.xml
    wayland-scanner client-header "$host" pd-surface-host-v1-client-protocol.h
    wayland-scanner private-code "$host" pd-surface-host-protocol.c

    # translucent menus and bars ask the compositor to blur what is behind them
    blur=${waylandProtocols}/share/wayland-protocols/staging/ext-background-effect/ext-background-effect-v1.xml
    wayland-scanner client-header "$blur" ext-background-effect-v1-client-protocol.h
    wayland-scanner private-code "$blur" ext-background-effect-protocol.c

    # mouse-look: pointer lock, confinement and relative motion, which neuswc implements
    constraints=${waylandProtocols}/share/wayland-protocols/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml
    wayland-scanner client-header "$constraints" pointer-constraints-unstable-v1-client-protocol.h
    wayland-scanner private-code "$constraints" pointer-constraints-protocol.c
    relative=${waylandProtocols}/share/wayland-protocols/unstable/relative-pointer/relative-pointer-unstable-v1.xml
    wayland-scanner client-header "$relative" relative-pointer-unstable-v1-client-protocol.h
    wayland-scanner private-code "$relative" relative-pointer-protocol.c

    # on a desktop compositor other than Argon, AppKit's own title bar asks for no server frame
    decoration=${waylandProtocols}/share/wayland-protocols/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml
    wayland-scanner client-header "$decoration" xdg-decoration-unstable-v1-client-protocol.h
    wayland-scanner private-code "$decoration" xdg-decoration-protocol.c

    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    cflags="
      -isysroot $DARWIN_SDK_ROOT
      -mmacosx-version-min=26.5
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
      -fno-stack-protector
      -I$PWD/staged
      -I$PWD
      -I${libSystem}/usr/include
      -I${coregraphics}/usr/include
      -I${corefoundation}/include
      -I${wayland}/include
      -I${xkbcommon}/include
      -I${libxcb}/include
    "

    # the Wayland and X11 backends define the same entry points, rpc_select.c exports them and picks one at run time
    $cc $cflags -DWS_BACKEND_WAYLAND -include rpc_backend.h -c rpc_wayland.c -o rpc_wayland.o
    $cc $cflags -DWS_BACKEND_X11 -include rpc_backend.h -c rpc_x11.c -o rpc_x11.o
    $cc $cflags -c rpc_select.c -o rpc_select.o
    $cc $cflags -c xdg-shell-protocol.c -o xdg-shell-protocol.o
    $cc $cflags -c alpha-modifier-v1-protocol.c -o alpha-modifier-v1-protocol.o
    $cc $cflags -c wlr-layer-shell-protocol.c -o wlr-layer-shell-protocol.o
    $cc $cflags -c linux-dmabuf-protocol.c -o linux-dmabuf-protocol.o
    $cc $cflags -c ext-background-effect-protocol.c -o ext-background-effect-protocol.o
    $cc $cflags -c wlr-output-management-protocol.c -o wlr-output-management-protocol.o
    $cc $cflags -c pd-window-position-protocol.c -o pd-window-position-protocol.o
    $cc $cflags -c pd-surface-host-protocol.c -o pd-surface-host-protocol.o
    $cc $cflags -c pointer-constraints-protocol.c -o pointer-constraints-protocol.o
    $cc $cflags -c relative-pointer-protocol.c -o relative-pointer-protocol.o
    $cc $cflags -c xdg-decoration-protocol.c -o xdg-decoration-protocol.o

    $cc \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib \
      -L${coregraphics}/usr/lib \
      -L${corefoundation}/usr/lib \
      -L${wayland}/lib \
      -L${xkbcommon}/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,/usr/lib/libWindowServer.dylib \
      -compatibility_version 1 -current_version 1 \
      -Wl,-rpath,/lib \
      rpc_select.o rpc_x11.o rpc_wayland.o xdg-shell-protocol.o wlr-layer-shell-protocol.o \
      linux-dmabuf-protocol.o alpha-modifier-v1-protocol.o \
      ext-background-effect-protocol.o \
      wlr-output-management-protocol.o \
      pd-window-position-protocol.o \
      pd-surface-host-protocol.o \
      pointer-constraints-protocol.o relative-pointer-protocol.o xdg-decoration-protocol.o \
      ${libxcb}/lib/libxcb-dri3.a ${libxcb}/lib/libxcb-present.a ${libxcb}/lib/libxcb-xkb.a ${libxcb}/lib/libxcb-xfixes.a ${libxcb}/lib/libxcb-render.a ${libxcb}/lib/libxcb-shm.a ${libxcb}/lib/libxcb-shape.a ${libxcb}/lib/libxcb-randr.a ${libxcb}/lib/libxcb-xinerama.a ${libxcb}/lib/libxcb.a \
      ${xkbcommon}/lib/libxkbcommon-x11.a ${libXau}/lib/libXau.a ${libXdmcp}/lib/libXdmcp.a \
      -lwayland-client -lwayland-cursor -lxkbcommon -lCoreGraphics -lCoreFoundation -lSystem \
      -o libWindowServer.dylib

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    mkdir -p $out/usr/lib $out/usr/include/WindowServer
    cp libWindowServer.dylib $out/usr/lib/
    cp *.h $out/usr/include/WindowServer/

    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "PureDarwin window-server RPC, serviced in process against Wayland or X11";
    platforms = platforms.unix;
  };
}
