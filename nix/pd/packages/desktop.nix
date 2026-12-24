# desktop.nix - GTK, Wayland and the desktop libraries, a part of packages.nix
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage, ... }:

{
  cairoGobject = callPackage ../../pkgs/gtk/cairo-gobject.nix {
    cairoReal = pkgs.cairo;
    appleSdk = pkgs.appleSdk;
  };
  epollShim = callPackage ../../pkgs/wayland/pd-epoll-shim.nix {
    src = ../../../src/Libraries/pd-epoll-shim;
    appleSdk = pkgs.appleSdk;
  };
  fcft = callPackage ../../pkgs/wayland/fcft.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    freetype = self.freetype2;
    harfbuzz = self.harfbuzzNoxBuild;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  foot = callPackage ../../pkgs/wayland/foot.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    xkbcommon = self.xkbcommonNoxBuild;
    freetype = self.freetype2;
    harfbuzz = self.harfbuzzNoxBuild;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  glib-networking = callPackage ../../pkgs/gtk/glib-networking.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNetworking = pkgs.glib-networking;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  # libdrm null on purpose: callPackage would fill it from scope and give the default build the drm backend,
  # only neuwldDrm and neuswcDrm below are meant to have it
  neuwld = callPackage ../../pkgs/wayland/neuwld.nix {
    libdrm = null;
    freetype = self.freetype2;
    mesaNox = self.mesa;
    src = ../../../src/ThirdParty/neuwld;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  # neuwld and neuswc on a kms node (PDDRMvirtio's card0) through PD's libdrm
  neuwldDrm = self.neuwld.override { libdrm = self.libdrm; };
  neuswcDrm = self.neuswc.override { libdrm = self.libdrm; neuwld = self.neuwldDrm; };
  sway = callPackage ../../pkgs/wayland/sway.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    freetype = self.freetype2;
    xcb = self.libxcb;
    src = ../../../src/ThirdParty/sway;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  tllist = callPackage ../../pkgs/wayland/tllist.nix { };
  wayland = callPackage ../../pkgs/wayland/wayland.nix {
    src = ../../../src/ThirdParty/wayland;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  waylandProtocols = callPackage ../../pkgs/wayland/wayland-protocols.nix {
    src = ../../../src/ThirdParty/wayland-protocols;
  };
  wlroots = callPackage ../../pkgs/wayland/wlroots.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    pdgopSource = ../../../src/Libraries/PDGOP;
    xcb = self.libxcb;
    src = ../../../src/ThirdParty/wlroots;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  atspi2Core = callPackage ../../pkgs/gtk/at-spi2-core.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) at-spi2-core meson ninja python3;
    appleSdk = pkgs.appleSdk;
  };
  cairo = callPackage ../../pkgs/gtk/cairo.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) cairo xorgproto;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  dbus = callPackage ../../pkgs/gtk/dbus.nix {
    inherit (pkgs) dbus meson ninja python3 xorgproto;
    appleSdk = pkgs.appleSdk;
  };
  fribidi = callPackage ../../pkgs/gtk/fribidi.nix {
    inherit (pkgs) fribidi;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  gdkPixbuf = callPackage ../../pkgs/gtk/gdk-pixbuf.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) gdk-pixbuf meson ninja python3;
    appleSdk = pkgs.appleSdk;
  };
  glib = callPackage ../../pkgs/gtk/glib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) glib;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  gtk3 = callPackage ../../pkgs/gtk/gtk3.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    mesa = self.mesaBuild;
    inherit (pkgs) gtk3 xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  gtkLayerShell = callPackage ../../pkgs/wayland/gtk-layer-shell.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    mesa = self.mesaBuild;
    inherit (pkgs) gtk-layer-shell xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  harfbuzz = callPackage ../../pkgs/gtk/harfbuzz.nix {
    inherit (pkgs) harfbuzz;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  libepoxy = callPackage ../../pkgs/gtk/libepoxy.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    mesa = self.mesaBuild;
    inherit (pkgs) libepoxy xorgproto meson ninja python3;
    appleSdk = pkgs.appleSdk;
  };
  libpng = callPackage ../../pkgs/gtk/libpng.nix {
    inherit (pkgs) libpng;
    appleSdk = pkgs.appleSdk;
  };
  libwnck = callPackage ../../pkgs/xfce/libwnck.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    startupNotification = self.startup-notification;
    inherit (pkgs) libwnck xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  neuswc = callPackage ../../pkgs/wayland/neuswc.nix {
    libdrm = null;
    # callPackage would find it, only neuswcXwayland has it
    xwayland = null;
    pdwmSource = ../../../src/Userspace/Argon/pdwm/pdwm.c;
    freetype = self.freetype2;
    mesaNox = self.mesa;
    xkbcommon = self.xkbcommonNoxBuild;
    src = ../../../src/ThirdParty/neuswc;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  # neuswc that runs X11 programs, for the images that ship Xwayland
  neuswcXwayland = self.neuswc.override {
    inherit (self) xwayland libxcb libXau libXdmcp;
  };
  pango = callPackage ../../pkgs/gtk/pango.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) pango;
    freetype = self.freetype2;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  vte = callPackage ../../pkgs/gtk/vte.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    version = "0.70.6";
    src = self.vteSrc;
    glibNative = pkgs.glib.dev;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  waylandScanner = callPackage ../../pkgs/wayland/wayland-scanner.nix {
    src = ../../../src/ThirdParty/wayland;
    inherit (pkgs) expat libxml2;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  atspi2CoreNox = self.atspi2Core.override { dbus = self.dbusNox; };
  cairoGobjectNox = self.cairoGobject.override { cairo = self.cairoNox; };
  cairoNox = self.cairo.override {
                withX11 = false;
                xorgproto = null; libX11 = null; libXext = null;
                libXrender = null; libxcb = null; libXau = null; libXdmcp = null;
              };
  dbusNox = self.dbus.override {
                withX11 = false;
                libX11 = null; libxcb = null; libXau = null; libXdmcp = null;
                xorgproto = null;
              };
  gtk3Nox = self.gtk3.override {
                withX11 = false;
                cairo = self.cairoNox;
                cairoGobject = self.cairoGobjectNox;
                pango = self.pangoNox;
                harfbuzz = self.harfbuzzNox;
                libepoxy = self.libepoxyNox;
                mesa = self.mesaNox;
                dbus = self.dbusNox;
                atspi2Core = self.atspi2CoreNox;
                xkbcommon = self.xkbcommonNox;
                libX11 = null;
                libxcb = null;
                libXau = null;
                libXdmcp = null;
                libXext = null;
                libXi = null;
                libXrender = null;
                libXrandr = null;
                libXfixes = null;
                libXcursor = null;
                xorgproto = null;
              };
  gtkLayerShellNox = self.gtkLayerShell.override {
                gtk3 = self.gtk3Nox;
                withX11 = false;
                atspi2Core = self.atspi2CoreNox;
                xkbcommon = self.xkbcommonNox;
                cairo = self.cairoNox;
                cairoGobject = self.cairoGobjectNox;
                pango = self.pangoNox;
                harfbuzz = self.harfbuzzNox;
                libepoxy = self.libepoxyNox;
                dbus = self.dbusNox;
                mesa = self.mesaNox;
                libX11 = null; libxcb = null; libXau = null; libXdmcp = null;
                libXext = null; libXi = null; libXrender = null; libXrandr = null;
                libXfixes = null; libXcursor = null; xorgproto = null;
              };
  harfbuzzNox = self.harfbuzz.override { cairo = self.cairoNox; };
  libepoxyNox = self.libepoxy.override {
                withX11 = false;
                mesa = self.mesaNox;
                libX11 = null; xorgproto = null;
              };
  pangoNox = self.pango.override {
                withX11 = false;
                cairo = self.cairoNox;
                harfbuzz = self.harfbuzzNox;
                libX11 = null; libxcb = null; libXext = null; libXrender = null;
                xorgproto = null;
              };
  swayNox = self.sway.override {
                withXwayland = false;
                wlroots = self.wlrootsNox;
                cairo = self.cairoNox;
                xkbcommon = self.xkbcommonNox;
                pango = self.pangoNox;
                harfbuzz = self.harfbuzzNox;
                xcb = null;
                xcbWm = null;
              };
  wlrootsNox = self.wlroots.override {
                withXwayland = false;
                xcb = null;
                xcbWm = null;
                xwayland = null;
                xkbcommon = self.xkbcommonNox;
              };
}
