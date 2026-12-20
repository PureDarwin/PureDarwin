# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# desktop.nix - the x86_64 desktop and graphics stack aliases, Xorg, GTK, mesa, the apps and the xfce desktop.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) appkitBuild appleSdk applicationservicesBuild arm64CrossToolchain atspi2CoreArm64Build cairoArm64Build
    cairoGobjectArm64Build coreFoundationBuild coreServicesBuild darwinCrossToolchain dbusArm64Build exoSrc
    expatArm64Build fontconfigArm64Build foundationBuild freetype2Arm64Build fribidiArm64Build garconSrc
    gdkPixbufArm64Build glibArm64Build gtk3Arm64Build gtkLayerShellArm64Build harfbuzzArm64Build iokitBuild isDarwin
    kc-tools lib libSystemArm64Build libSystemBuild libcxxDylibBuild libcxxabiDylibBuild libdisplayInfoArm64Build
    libepoxyArm64Build libffiArm64Build libiconvArm64Build libiconvBuild libobjcBuild libpngArm64Build
    libwnckArm64Build libxfce4uiSrc mesaArm64Build nativeLd pangoArm64Build pcre2Arm64Build pd pkgs quartzcoreBuild
    startupNotificationArm64Build system thunarSrc vteArm64Build waylandArm64Build waylandBuild waylandProtocolsBuild
    waylandScannerBuild windowserverBuild xcbArm64Build xfce4AppfinderSrc xfce4PanelSrc xfce4SessionSrc
    xfce4SettingsSrc xfce4TerminalSrc xfconfSrc xfdesktopSrc xfwm4Src xkbcommonArm64Build xkbcommonBuild
    xlibArm64Build xvfbLibICEArm64Build xvfbLibSMArm64Build xvfbLibXauArm64Build xvfbLibXcompositeArm64Build
    xvfbLibXcursorArm64Build xvfbLibXdamageArm64Build xvfbLibXdmcpArm64Build xvfbLibXextArm64Build
    xvfbLibXfixesArm64Build xvfbLibXiArm64Build xvfbLibXineramaArm64Build xvfbLibXpresentArm64Build
    xvfbLibXrandrArm64Build xvfbLibXrenderArm64Build xvfbLibXresArm64Build xvfbPixmanArm64Build xvfbZlibArm64Build;
  userlandBuild = pd.x86_64.userland;
  # Wayland-only image: the same userland without the Xorg DDX drivers,
  # which are what drag the whole Xorg tree into the build graph.
  # startx stays in the target list - it is plain libSystem and only
  # execs Xorg at runtime, so it costs no dependency, and its install
  # rule is unconditional in CMake. It is removed from the image in
  # splitBaseSystemWayland instead.
  userlandNoxBuild = pd.x86_64.userlandNox;
  tccBuild = pd.x86_64.tcc;
  cctoolsBuild = pd.x86_64.cctools;
  xvfbPixmanBuild = pd.x86_64.pixman;
  xvfbLibXauBuild = pd.x86_64.libXau;
  xvfbLibXdmcpBuild = pd.x86_64.libXdmcp;
  xvfbZlibBuild = pd.x86_64.zlib;
  # Always shared: fontconfig is a dylib and records a dependency on
  # /lib/libfreetype.6.N.dylib, so a static freetype cannot satisfy it.
  freetype2Build = pd.x86_64.freetype2;
  libfontencBuild = pd.x86_64.libfontenc;
  xvfbLibXfont2Build = pd.x86_64.libXfont2;
  xlibBuild = pd.x86_64.libX11;
  xcbBuild = pd.x86_64.libxcb;
  xcbUtilBuild = pd.x86_64.libxcb-util;
  xcbKeysymsBuild = pd.x86_64.libxcb-keysyms;
  xcbWmBuild = pd.x86_64.xcbWm;
  xcbRenderUtilBuild = pd.x86_64.libxcb-render-util;
  xcbImageBuild = pd.x86_64.libxcb-image;
  xcbCursorBuild = pd.x86_64.libxcbcursor;
  xcbXrmBuild = pd.x86_64.xcb-util-xrm;
  libevBuild = pd.x86_64.libev;
  pcre2Build = pd.x86_64.pcre2;
  yajlBuild = pd.x86_64.yajl;
  startupNotificationBuild = pd.x86_64.startup-notification;
  cairoBuild = pd.x86_64.cairo;
  libffiBuild = pd.x86_64.libffi;
  glibBuild = pd.x86_64.glib;
  expatBuild = pd.x86_64.expat;
  fontconfigBuild = pd.x86_64.fontconfig;
  fribidiBuild = pd.x86_64.fribidi;
  harfbuzzBuild = pd.x86_64.harfbuzz;
  pangoBuild = pd.x86_64.pango;
  i3Build = pd.x86_64.i3;
  i3statusShimBuild = pd.x86_64.i3statusShim;
  xvfbLibICEBuild = pd.x86_64.libICE;
  xvfbLibSMBuild = pd.x86_64.libSM;
  xvfbLibXtBuild = pd.x86_64.libXt;
  xvfbLibXextBuild = pd.x86_64.libXext;
  xvfbLibXmuBuild = pd.x86_64.libXmu;
  xvfbLibXpmBuild = pd.x86_64.libXpm;
  xvfbLibXawBuild = pd.x86_64.libXaw;
  xvfbLibXkbfileBuild = pd.x86_64.libxkbfile;
  xkbcompBuild = pd.x86_64.xkbcomp;
  xvfbFontsBuild = pd.x86_64.xvfbFonts;
  xkeyboardConfigBuild = pd.x86_64.xkeyboardConfig;
  xlibLocaleBuild = pd.x86_64.xlibLocale;
  libzDylibBuild = pd.x86_64.libzDylib;
  libcurlDylibBuild = pd.x86_64.libcurl;
  dbusBuild = pd.x86_64.dbus;
  libxml2Build = pd.x86_64.libxml2;
  atspi2CoreBuild = pd.x86_64.atspi2Core;
  libutf8procBuild = pd.x86_64.libutf8proc;
  libepoxyBuild = pd.x86_64.libepoxy;
  pdVirglShimBuild = pd.x86_64.pdVirglShim;
  mesaBuild = pd.x86_64.mesaBuild;
  gluBuild = pd.x86_64.gluBuild;
  gluNoxBuild = pd.x86_64.gluNox;
  mesaDemosBuild = pd.x86_64.mesaDemos;
  # A Mac already has cctools' otool/install_name_tool in nixpkgs.
  hostOtoolBuild =
    if isDarwin then pkgs.cctools
    else pkgs.callPackage ../pkgs/toolchain/host-otool.nix { };
  # aarch64 Windows PE toolchain (llvm-mingw equivalent) for Wine's
  # new WoW64 on arm64. See the file for the two nixpkgs bugs it works around.
  fexWow64Build = pd.x86_64.fex-wow64;

  mingwAarch64 =
    import ../pkgs/toolchain/mingw-aarch64.nix {
      inherit pkgs system;
      # 21 hits the AArch64 SEH unwind backend bug on Wine's concrt140.
      llvmVersion = "22";
    };

  # Cross-built for the target triple, so the host does not matter; on a
  # Darwin host leaving it out left libSystems export list demanding
  # 128-bit builtins that nothing defined.
  compilerRtBuild =
    pkgs.callPackage ../pkgs/toolchain/compiler-rt.nix {
      inherit darwinCrossToolchain nativeLd;
      nativeMesonTools = nativeMesonToolsDir;
      llvmSrc = pkgs.llvmPackages_21.libllvm.monorepoSrc;
      llvmVersion = pkgs.llvmPackages_21.llvm.version;
    };
  # dsymutil for the guest toolchain: clang runs it after every -g link on Darwin, so
  # configure link tests fail without it. Same configuration as llvm-cross, only this tool
  dsymutilBuild = llvmCrossBuild.overrideAttrs (old: {
    pname = "puredarwin-dsymutil";
    meta = old.meta or { } // { license = pkgs.llvmPackages_21.llvm.meta.license; };
    buildPhase = "ninja -C build dsymutil";
    # libLLVM is found at /usr/lib in the image, as llvm-cross stamps it, never through an rpath
    installPhase = ''
      install -Dm755 build/bin/dsymutil $out/usr/bin/dsymutil
      ${nativeMesonToolsDir}/bin/install_name_tool -change @rpath/libLLVM.dylib /usr/lib/libLLVM.dylib $out/usr/bin/dsymutil
    '';
  });
  llvmCrossBuild =
    pkgs.callPackage ../pkgs/toolchain/llvm-cross.nix {
      inherit darwinCrossToolchain nativeLd;
      libSystem = pd.x86_64.libSystemLink;
      nativeMesonTools = nativeMesonToolsDir;
      llvmSrc = pkgs.llvmPackages_21.libllvm.monorepoSrc;
      llvmVersion = pkgs.llvmPackages_21.llvm.version;
      nativeTblgen = "${pkgs.llvmPackages_21.llvm}/bin/llvm-tblgen";
      nativeLlvmConfig = "${pkgs.llvmPackages_21.llvm.dev}/bin/llvm-config";
    };
  # WebKitGTK's mandatory dependencies (Source/cmake/OptionsGTK.cmake).
  # Independently useful: sqlite3, libjpeg and libsoup have no other
  # provider in this tree.
  libgpgErrorBuild = pd.x86_64.libgpg-error;
  libtasn1Build = pd.x86_64.libtasn1;
  sqliteBuild = pd.x86_64.sqlite;
  webkitgtkBuild = pd.x86_64.webkitgtk;
  libsoupBuild = pd.x86_64.libsoup;
  nghttp2Build = pd.x86_64.nghttp2;
  libpslBuild = pd.x86_64.libpsl;
  libwebpBuild = pd.x86_64.libwebp;
  libjpegBuild = pd.x86_64.libjpeg;
  libgcryptBuild = pd.x86_64.libgcrypt;
  kcToolsGuestBuild =
    pkgs.callPackage ../pkgs/toolchain/kc-tools-guest.nix {
      inherit darwinCrossToolchain nativeLd;
      libSystem = libSystemBuild;
      kcToolsSrc = kc-tools;
      inherit (pkgs) cmake ninja;
    };
  clangCrossBuild =
    pkgs.callPackage ../pkgs/toolchain/clang-cross.nix {
      inherit darwinCrossToolchain nativeLd;
      libSystem = pd.x86_64.libSystemLink;
      nativeMesonTools = nativeMesonToolsDir;
      llvm = llvmCrossBuild;
      llvmSrc = pkgs.llvmPackages_21.libllvm.monorepoSrc;
      llvmVersion = pkgs.llvmPackages_21.llvm.version;
      nativeTblgen = "${pkgs.llvmPackages_21.llvm}/bin/llvm-tblgen";
    };
  # On a Darwin host cctools already provides both tools, so the
  # cross-built host otool is only needed elsewhere.
  nativeMesonToolsDir =
    pkgs.runCommand "puredarwin-native-meson-tools" { } (
      let toolsdir = "${hostOtoolBuild}"; in ''
      mkdir -p $out/bin
      ln -s ${toolsdir}/bin/otool $out/bin/otool
      ln -s ${toolsdir}/bin/install_name_tool $out/bin/install_name_tool
    '');
  libpngBuild = pd.x86_64.libpng;
  libcrocoBuild = pd.x86_64.libcroco;

  # Only gettext-runtime is built: it is what produces libintl, and the
  # gettext-tools half is a build-host toolchain (msgfmt/xgettext) that
  # nothing on the guest needs.
  gettextBuild = pd.x86_64.gettext;

  librsvgBuild = pd.x86_64.librsvg;

  cairoGobjectBuild = pd.x86_64.cairoGobject;
  gdkPixbufBuild = pd.x86_64.gdkPixbuf;
  gtk3Build = pd.x86_64.gtk3;
  onyx2dBuild = pd.x86_64.onyx2d;
  # the CoreGraphics calls the official Firefox build imports, run at boot in image-cg-test
  cgFfTestsBuild = pd.x86_64.cg-ff-tests;
  coregraphicsBuild = pd.x86_64.coregraphics;
  coretextBuild = pd.x86_64.coretext;
  coredataBuild = pd.x86_64.coredata;
  # pdres: display modes listed and switched from a shell, through CoreGraphics as Settings does
  pdresBuild = pd.x86_64.pdres;
  cgScreenDemoBuild = pd.x86_64.cg-screen-demo;
  terminalBuild = pd.x86_64.terminal;
  # the system menu bar, the server AppKit apps publish their menus to
  menubarBuild = pd.x86_64.menubar;
  # /usr/share/locale: UTF-8, en_US.UTF-8 and C.UTF-8, built with adv_cmds on the host
  localeDataBuild = pd.x86_64.localeData;
  # title bars for Wayland windows that are not AppKit's, drawn with AppKit's frame code
  pddecorBuild = pd.x86_64.pddecor;
  # the desktop picture and the dock bar
  dockBuild = pd.x86_64.dock;
  # the AppKit control gallery that is compared against macOS
  uigalleryBuild = pd.x86_64.uigallery;
  # the file browser the dock's Files tile opens
  finderBuild = pd.x86_64.finder;
  # the built-in utility apps, all built the same way with UtilityKit
  utilityApp = args:
    pkgs.callPackage ../pkgs/apps/utility-app.nix ({
      librsvg = pkgs.librsvg;
      iokit = iokitBuild;
      inherit darwinCrossToolchain nativeLd;
      libSystem = libSystemBuild;
      libobjc = libobjcBuild;
      corefoundation = coreFoundationBuild;
      foundation = foundationBuild;
      appkit = appkitBuild;
      onyx2d = onyx2dBuild;
      coretext = coretextBuild;
      quartzcore = quartzcoreBuild;
      coregraphics = coregraphicsBuild;
      applicationservices = applicationservicesBuild;
      coreservices = coreServicesBuild;
      windowserver = windowserverBuild;
      openglFramework = openglFrameworkNoxBuild;
      mesa = mesaNoxBuild;
      src = ../../src/Userspace/Argon;
    } // args);
  textEditorBuild = pd.x86_64.text-editor;
  activityBuild = pd.x86_64.activity;
  logsBuild = pd.x86_64.logs;
  imageViewerBuild = utilityApp { appName = "Image Viewer"; appDir = "ImageViewer"; iconSvg = "imageviewer.svg"; description = "PureDarwin Image Viewer: pictures and their folder"; };
  screenshotBuild = pd.x86_64.screenshot;
  disksBuild = pd.x86_64.disks;
  utilityAppBuilds = [ textEditorBuild activityBuild logsBuild imageViewerBuild screenshotBuild disksBuild ];
  # PureDarwin's own system settings
  settingsBuild = pd.x86_64.settings;
  # the hardware report behind About PureDarwin's More Info
  systemInformationBuild = pd.x86_64.system-information;
  # the basic calculator the Dock and Lookout open
  calculatorBuild = pd.x86_64.calculator;
  # Install PureDarwin, the app over pdinstall
  installerBuild = pd.x86_64.installer;
  # the login screen and dsuser, local accounts kept in dslocal
  loginwindowBuild = pd.x86_64.loginwindow;
  # Argon, the desktop session: neuswc, the Dock, the menu bar and Terminal from launchd
  waylandSessionBuild = pd.x86_64.argon-session;
  systemFontsBuild = pd.x86_64.systemFonts;
  sharedMimeInfoBuild = pd.x86_64.shared-mime-info;
  minibrowserAppBuild = pd.x86_64.minibrowser-app;
  webAppBuild = pd.x86_64.web;
  # Wayland-only image: cairo/dbus/mesa each bake an libX11 path into
  # their output unless their X11 backends are configured out.
  cairoNoxBuild = pd.x86_64.cairoNox;
  dbusNoxBuild = pd.x86_64.dbusNox;
  mesaNoxBuild = pd.x86_64.mesaNox;
  mesaAmdgpuBuild = pd.x86_64.mesaAmdgpu;
  # the system mesa: radeonsi, crocus, iris and nouveau by the drm device's pci id, else virgl or llvmpipe
  mesaGpuBuild = pd.x86_64.mesaGpu;
  openglFrameworkNoxBuild = pd.x86_64.openglFrameworkNox;
  mesaDemosNoxBuild = pd.x86_64.mesaDemosNox;
  # librsvg takes an explicit deps list rather than a cairo argument, so
  # the nox cairo has to be substituted into it by hand.
  librsvgNoxBuild = pd.x86_64.librsvgNox;
  libepoxyNoxBuild = pd.x86_64.libepoxyNox;
  fastfetchNoxBuild = pd.x86_64.fastfetchNox;
  harfbuzzNoxBuild = pd.x86_64.harfbuzzNox;
  atspi2CoreNoxBuild = pd.x86_64.atspi2CoreNox;
  cairoGobjectNoxBuild = pd.x86_64.cairoGobjectNox;
  xkbcommonNoxBuild = pd.x86_64.xkbcommonNox;
  pangoNoxBuild = pd.x86_64.pangoNox;
  gtk3NoxBuild = pd.x86_64.gtk3Nox;
  gtkLayerShellNoxBuild = pd.x86_64.gtkLayerShellNox;
  libwnckBuild = pd.x86_64.libwnck;
  gtkLayerShellBuild = pd.x86_64.gtkLayerShell;
  xvfbBuild = pd.x86_64.xvfb;
  xvfbLibxcvtBuild = pd.x86_64.libxcvt;
  xorgBuild = pd.x86_64.xorg;
  pdsurfaceBuild = pd.x86_64.pdsurface;
  libgbmBuild = pd.x86_64.libgbm;
  libdrmBuild = pd.x86_64.libdrm;
  libdrmAmdgpuBuild = pd.x86_64.libdrmAmdgpu;
  libvaBuild = pd.x86_64.libva;
  libelfBuild = pd.x86_64.libelf;
  jsoncBuild = pd.x86_64.jsonc;
  xwaylandBuild = pd.x86_64.xwayland;
  xvfbLibXrenderBuild = pd.x86_64.libXrender;
  # libGL's direct-rendering path calls into XF86VidMode for refresh
  # rate reporting, so glx-direct=true needs this.
  xvfbLibXxf86vmBuild = pd.x86_64.xvfbLibXxf86vm;
  xvfbLibXfixesBuild = pd.x86_64.libXfixes;
  xvfbLibXcursorBuild = pd.x86_64.libXcursor;
  xvfbLibXrandrBuild = pd.x86_64.libXrandr;
  # XFCE desktop (see nix/xfce.nix).
  xfceDesktop = import ../xfce.nix {
    inherit lib;
    inherit atspi2CoreBuild;
    inherit cairoBuild;
    inherit cairoGobjectBuild;
    inherit darwinCrossToolchain;
    inherit dbusBuild;
    inherit exoSrc;
    inherit expatBuild;
    inherit fontconfigBuild;
    inherit freetype2Build;
    inherit fribidiBuild;
    inherit garconSrc;
    inherit gdkPixbufBuild;
    inherit glibBuild;
    inherit gtk3Build;
    inherit gtkLayerShellBuild;
    inherit mesaBuild;
    inherit waylandBuild;
    inherit waylandProtocolsBuild;
    inherit waylandScannerBuild;
    inherit xkbcommonBuild;
    inherit harfbuzzBuild;
    inherit isDarwin;
    inherit libSystemBuild;
    inherit libdisplayInfoBuild;
    inherit libepoxyBuild;
    inherit libffiBuild;
    inherit libiconvBuild;
    inherit libpngBuild;
    inherit libwnckBuild;
    inherit libxfce4uiSrc;
    inherit nativeLd;
    inherit nativeMesonToolsDir;
    inherit pangoBuild;
    inherit pcre2Build;
    inherit pkgs;
    inherit startupNotificationBuild;
    inherit thunarSrc;
    inherit vteBuild;
    inherit xcbBuild;
    inherit xfce4AppfinderSrc;
    inherit xfce4PanelSrc;
    inherit xfce4SessionSrc;
    inherit xfce4SettingsSrc;
    inherit xfce4TerminalSrc;
    inherit xfconfSrc;
    inherit xfdesktopSrc;
    inherit xfwm4Src;
    inherit xlibBuild;
    inherit xvfbLibICEBuild;
    inherit xvfbLibSMBuild;
    inherit xvfbLibXauBuild;
    inherit xvfbLibXcompositeBuild;
    inherit xvfbLibXcursorBuild;
    inherit xvfbLibXdamageBuild;
    inherit xvfbLibXdmcpBuild;
    inherit xvfbLibXextBuild;
    inherit xvfbLibXfixesBuild;
    inherit xvfbLibXiBuild;
    inherit xvfbLibXineramaBuild;
    inherit xvfbLibXpresentBuild;
    inherit xvfbLibXrandrBuild;
    inherit xvfbLibXrenderBuild;
    inherit xvfbLibXresBuild;
    inherit xvfbPixmanBuild;
    inherit xvfbZlibBuild;
  };
  xfceDesktopArm64 = import ../xfce.nix {
    inherit lib;
    targetTriple = "arm64-apple-darwin20.4";
    atspi2CoreBuild = atspi2CoreArm64Build;
    cairoBuild = cairoArm64Build;
    cairoGobjectBuild = cairoGobjectArm64Build;
    darwinCrossToolchain = arm64CrossToolchain;
    dbusBuild = dbusArm64Build;
    inherit exoSrc;
    expatBuild = expatArm64Build;
    fontconfigBuild = fontconfigArm64Build;
    freetype2Build = freetype2Arm64Build;
    fribidiBuild = fribidiArm64Build;
    inherit garconSrc;
    gdkPixbufBuild = gdkPixbufArm64Build;
    glibBuild = glibArm64Build;
    gtk3Build = gtk3Arm64Build;
    gtkLayerShellBuild = gtkLayerShellArm64Build;
    mesaBuild = mesaArm64Build;
    waylandBuild = waylandArm64Build;
    inherit waylandProtocolsBuild;
    inherit waylandScannerBuild;
    xkbcommonBuild = xkbcommonArm64Build;
    harfbuzzBuild = harfbuzzArm64Build;
    inherit isDarwin;
    libSystemBuild = libSystemArm64Build;
    libdisplayInfoBuild = libdisplayInfoArm64Build;
    libepoxyBuild = libepoxyArm64Build;
    libffiBuild = libffiArm64Build;
    libiconvBuild = libiconvArm64Build;
    libpngBuild = libpngArm64Build;
    libwnckBuild = libwnckArm64Build;
    inherit libxfce4uiSrc;
    inherit nativeLd;
    inherit nativeMesonToolsDir;
    pangoBuild = pangoArm64Build;
    pcre2Build = pcre2Arm64Build;
    inherit pkgs;
    startupNotificationBuild = startupNotificationArm64Build;
    inherit thunarSrc;
    vteBuild = vteArm64Build;
    xcbBuild = xcbArm64Build;
    inherit xfce4AppfinderSrc;
    inherit xfce4PanelSrc;
    inherit xfce4SessionSrc;
    inherit xfce4SettingsSrc;
    inherit xfce4TerminalSrc;
    inherit xfconfSrc;
    inherit xfdesktopSrc;
    inherit xfwm4Src;
    xlibBuild = xlibArm64Build;
    xvfbLibICEBuild = xvfbLibICEArm64Build;
    xvfbLibSMBuild = xvfbLibSMArm64Build;
    xvfbLibXauBuild = xvfbLibXauArm64Build;
    xvfbLibXcompositeBuild = xvfbLibXcompositeArm64Build;
    xvfbLibXcursorBuild = xvfbLibXcursorArm64Build;
    xvfbLibXdamageBuild = xvfbLibXdamageArm64Build;
    xvfbLibXdmcpBuild = xvfbLibXdmcpArm64Build;
    xvfbLibXextBuild = xvfbLibXextArm64Build;
    xvfbLibXfixesBuild = xvfbLibXfixesArm64Build;
    xvfbLibXiBuild = xvfbLibXiArm64Build;
    xvfbLibXineramaBuild = xvfbLibXineramaArm64Build;
    xvfbLibXpresentBuild = xvfbLibXpresentArm64Build;
    xvfbLibXrandrBuild = xvfbLibXrandrArm64Build;
    xvfbLibXrenderBuild = xvfbLibXrenderArm64Build;
    xvfbLibXresBuild = xvfbLibXresArm64Build;
    xvfbPixmanBuild = xvfbPixmanArm64Build;
    xvfbZlibBuild = xvfbZlibArm64Build;
  };
  xfconfArm64 = xfceDesktopArm64.xfconfBuild;
  libxfce4utilArm64 = xfceDesktopArm64.libxfce4utilBuild;
  libxfce4uiArm64 = xfceDesktopArm64.libxfce4uiBuild;
  xfwm4Arm64 = xfceDesktopArm64.xfwm4Build;
  libxfce4windowingArm64 = xfceDesktopArm64.libxfce4windowingBuild;
  garconArm64 = xfceDesktopArm64.garconBuild;
  exoArm64 = xfceDesktopArm64.exoBuild;
  xfce4SessionArm64 = xfceDesktopArm64.xfce4SessionBuild;
  xfce4PanelArm64 = xfceDesktopArm64.xfce4PanelBuild;
  xfdesktopArm64 = xfceDesktopArm64.xfdesktopBuild;
  xfce4TerminalArm64 = xfceDesktopArm64.xfce4TerminalBuild;
  xfce4SettingsArm64 = xfceDesktopArm64.xfce4SettingsBuild;
  xfce4AppfinderArm64 = xfceDesktopArm64.xfce4AppfinderBuild;
  thunarArm64 = xfceDesktopArm64.thunarBuild;
  inherit (xfceDesktop)
    xfconfBuild
    libxfce4utilBuild
    libxfce4uiBuild
    xfwm4Build
    libxfce4windowingBuild
    garconBuild
    exoBuild
    xfce4SessionBuild
    xfce4PanelBuild
    xfdesktopBuild
    xfce4TerminalBuild
    xfce4SettingsBuild
    xfce4AppfinderBuild
    thunarBuild
    ;
  cursorThemeBuild = pd.x86_64.cursorTheme;
  iconThemesBuild = pd.x86_64.iconThemes;
  libdisplayInfoBuild = pd.x86_64.libdisplayInfo;
  glibNetworkingBuild = pd.x86_64.glib-networking;

  vteBuild = pd.x86_64.vte;
  xrandrBuild = pd.x86_64.xrandr;
  xrdbBuild = pd.x86_64.xrdb;
  xinitBuild = pd.x86_64.xinit;
  iceauthBuild = pd.x86_64.iceauth;
  xvfbLibXineramaBuild = pd.x86_64.xvfbLibXinerama;
  xvfbLibXresBuild = pd.x86_64.libXres;
  xvfbLibXcompositeBuild = pd.x86_64.libXcomposite;
  xvfbLibXdamageBuild = pd.x86_64.libXdamage;
  xvfbLibXpresentBuild = pd.x86_64.xvfbLibXpresent;
  libXftBuild = pd.x86_64.libXft;
  dmenuBuild = pd.x86_64.dmenu;
  xvfbLibXiBuild = pd.x86_64.libXi;
  xeyesBuild = pd.x86_64.xeyes;
  xclockBuild = pd.x86_64.xclock;
  xcalcBuild = pd.x86_64.xcalc;
  xmessageBuild = pd.x86_64.xmessage;
  fltkBuild = pd.x86_64.fltk;
  mkSharedXorgLib = args: pkgs.callPackage ../pkgs/x11/xorg-cross-lib.nix ({
    inherit darwinCrossToolchain nativeLd;
    libSystem = pd.x86_64.libSystemLink;
    nativeMesonTools = nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
  } // args);

  libXauSharedBuild = pd.x86_64.libXauSharedBuild;
  libXdmcpSharedBuild = pd.x86_64.libXdmcpSharedBuild;
  libxcbSharedBuild = pd.x86_64.libxcbSharedBuild;
  libX11SharedBuild = pd.x86_64.libX11SharedBuild;
  libXextSharedBuild = pd.x86_64.libXextSharedBuild;
  libXrenderSharedBuild = pd.x86_64.libXrenderSharedBuild;
  libXfixesSharedBuild = pd.x86_64.libXfixesSharedBuild;
  libXiSharedBuild = pd.x86_64.libXiSharedBuild;
  libXrandrSharedBuild = pd.x86_64.libXrandrSharedBuild;
  libXxf86vmSharedBuild = pd.x86_64.libXxf86vm;
  libXcursorSharedBuild = pd.x86_64.libXcursorSharedBuild;

  # Wine's schannel/bcrypt TLS backend is GnuTLS-only
  vulkanToolsBuild = pd.x86_64.vulkan-tools;
  libdrmVirtgpuBuild = pd.x86_64.libdrmVirtgpu;
  mesaVenusBuild =
    pkgs.callPackage ../pkgs/mesa/mesa-venus.nix rec {
      version = "26.0.3";
      src = pkgs.fetchurl {
        url = "https://archive.mesa3d.org/mesa-${version}.tar.xz";
        sha256 = "0d71d6vslcmyr94bma7cvacz0dzrgc3hzf5nni2sm2cf68yl9dyx";
      };
      nativeMesonTools = nativeMesonToolsDir;
      inherit darwinCrossToolchain nativeLd appleSdk;
      libSystem = libSystemBuild;
      libcxxDylib = libcxxDylibBuild;
      libcxxabiDylib = libcxxabiDylibBuild;
      zlib = xvfbZlibBuild;
      libdrmVirtgpu = libdrmVirtgpuBuild;
      inherit (pkgs) meson ninja pkg-config python3 bison flex glslang;
    };
  venusTestsBuild = pd.x86_64.venus-tests;
  # venus with x11 and wayland wsi, and the Metal demos (pdmtl window, Indium tests) windowed on PD
  mesaVenusWsiBuild =
    mesaVenusBuild.override {
      withX11 = true;
      withWayland = true;
      wayland = waylandBuild;
      waylandProtocols = waylandProtocolsBuild;
      waylandScanner = waylandScannerBuild;
      libX11 = libX11SharedBuild;
      libxcb = libxcbSharedBuild;
      libXau = libXauSharedBuild;
      libXdmcp = libXdmcpSharedBuild;
      libxshmfence = libxshmfenceSharedBuild;
      inherit (pkgs) xorgproto;
    };
  # the wayland-only vulkan stack for image-wayland-minimal, so it carries no x11 client libraries
  vulkanLoaderNoxBuild = pd.x86_64.vulkanLoaderNox;
  vulkanToolsNoxBuild = pd.x86_64.vulkanToolsNox;
  mesaVenusWaylandBuild =
    mesaVenusBuild.override {
      withWayland = true;
      wayland = waylandBuild;
      waylandProtocols = waylandProtocolsBuild;
      waylandScanner = waylandScannerBuild;
    };
  # the same on the stock libdrm and /dev/dri/renderD128, no libdrm-virtgpu
  mesaVenusDrmBuild = mesaVenusWaylandBuild.override {
    directDrm = true;
    libdrmVirtgpu = pd.x86_64.libdrm;
  };
  venusTestsNoxBuild = pd.x86_64.venusTestsNox;
  # the Metal demos on the same loader, GLFW dlopens its window system, so Wayland needs no x11 libraries
  metalPdNoxBuild = pd.x86_64.metalPdNox;
  metalObjcPdNoxBuild = pd.x86_64.metalObjcPdNox;
  metalAppleSamplesNoxBuild = pd.x86_64.metalAppleSamplesNox;
  glfwPdBuild = pd.x86_64.glfw;
  spirvCrossPdBuild = pd.x86_64.spirvCross;
  metalPdBuild = pd.x86_64.metal-pd;
  # mslc for Metal.framework's newLibraryWithSource:, loaded into PD's clang
  mslcPdBuild = pd.x86_64.mslc-pd;
  metalObjcPdBuild = pd.x86_64.metalObjc;
  # MetalPerformanceShaders' image kernels on PD's Metal
  mpsBuild = pd.x86_64.mps;
  mpsNoxBuild = pd.x86_64.mpsNox;
  iosurfaceBuild = pd.x86_64.iosurface;
  akffTestBuild = pd.x86_64.akff-test;
  argonGfxTestBuild = pd.x86_64.argon-gfx-test;
  carbonBuild = pd.x86_64.carbon;
  # sharing, plane and GL tests for IOSurface, for test images only
  iosurfaceTestsBuild = pd.x86_64.iosurface-tests;
  audiotoolboxBuild = pd.x86_64.audiotoolbox;
  # VK_EXT_metal_surface as an implicit layer over CAMetalLayer's Wayland subsurface
  pdMetalSurfaceBuild = pd.x86_64.pd-metal-surface;
  pcmplayBuild = pd.x86_64.pcmplay;
  coreaudiodBuild = pd.x86_64.coreaudiod;
  # apple's framework install paths (CoreFoundation re-export shim, Versions/C) for Xcode-built apps
  frameworkCompatBuild = pd.x86_64.framework-compat;
  # the Cocoa.framework umbrella over Foundation, AppKit and CoreData that Xcode-built apps link
  cocoaBuild = pd.x86_64.cocoa;
  # CoreMedia, UniformTypeIdentifiers, ImageIO, UserNotifications, ScreenCaptureKit, GameKit
  appFrameworksBuild = pd.x86_64.appFrameworks;
  # tests for the frameworks the official Firefox build links, run at boot in image-frameworks-test
  frameworksFfTestsBuild = pd.x86_64.frameworks-ff-tests;
  # apple's Metal samples (MIT) on PD's Metal, MetalKit and AppKit storyboards
  # mslc for the build host, compiling the samples' shaders at build time
  mslcHostBuild = pd.x86_64.mslc;
  metalAppleSamplesBuild = pd.x86_64.metal-apple-samples;
  vulkanLoaderBuild = pd.x86_64.vulkanLoader;
  libxshmfenceSharedBuild = pd.x86_64.libxshmfence;
  nettleSharedBuild = pd.x86_64.nettle-shared;
  gnutlsSharedBuild = pd.x86_64.gnutls;

  wineToolsBuild = pd.x86_64.wineTools;

  wineBuild = pd.x86_64.wine;

  dilloBuild = pd.x86_64.dillo;
in
{ inherit activityBuild akffTestBuild appFrameworksBuild argonGfxTestBuild atspi2CoreBuild atspi2CoreNoxBuild
    audiotoolboxBuild cairoBuild cairoGobjectBuild cairoGobjectNoxBuild cairoNoxBuild calculatorBuild carbonBuild
    cctoolsBuild cgFfTestsBuild cgScreenDemoBuild clangCrossBuild cocoaBuild compilerRtBuild coreaudiodBuild
    coredataBuild coregraphicsBuild coretextBuild cursorThemeBuild dbusBuild dbusNoxBuild dilloBuild disksBuild
    dmenuBuild dockBuild dsymutilBuild exoArm64 exoBuild expatBuild fastfetchNoxBuild fexWow64Build finderBuild
    fltkBuild fontconfigBuild frameworkCompatBuild frameworksFfTestsBuild freetype2Build fribidiBuild garconArm64
    garconBuild gdkPixbufBuild gettextBuild glfwPdBuild glibBuild glibNetworkingBuild gluBuild gluNoxBuild
    gnutlsSharedBuild gtk3Build gtk3NoxBuild gtkLayerShellBuild gtkLayerShellNoxBuild harfbuzzBuild harfbuzzNoxBuild
    hostOtoolBuild i3Build i3statusShimBuild iceauthBuild iconThemesBuild imageViewerBuild installerBuild
    iosurfaceBuild iosurfaceTestsBuild jsoncBuild kcToolsGuestBuild libX11SharedBuild libXauSharedBuild
    libXcursorSharedBuild libXdmcpSharedBuild libXextSharedBuild libXfixesSharedBuild libXftBuild libXiSharedBuild
    libXrandrSharedBuild libXrenderSharedBuild libXxf86vmSharedBuild libcrocoBuild libcurlDylibBuild
    libdisplayInfoBuild libdrmAmdgpuBuild libdrmBuild libdrmVirtgpuBuild libelfBuild libepoxyBuild libepoxyNoxBuild
    libevBuild libffiBuild libfontencBuild libgbmBuild libgcryptBuild libgpgErrorBuild libjpegBuild libpngBuild
    libpslBuild librsvgBuild librsvgNoxBuild libsoupBuild libtasn1Build libutf8procBuild libvaBuild libwebpBuild
    libwnckBuild libxcbSharedBuild libxfce4uiArm64 libxfce4uiBuild libxfce4utilArm64 libxfce4utilBuild
    libxfce4windowingArm64 libxfce4windowingBuild libxml2Build libxshmfenceSharedBuild libzDylibBuild llvmCrossBuild
    localeDataBuild loginwindowBuild logsBuild menubarBuild mesaAmdgpuBuild mesaBuild mesaDemosBuild mesaDemosNoxBuild
    mesaGpuBuild mesaNoxBuild mesaVenusBuild mesaVenusDrmBuild mesaVenusWaylandBuild mesaVenusWsiBuild
    metalAppleSamplesBuild metalAppleSamplesNoxBuild metalObjcPdBuild metalObjcPdNoxBuild metalPdBuild metalPdNoxBuild
    mingwAarch64 minibrowserAppBuild mkSharedXorgLib mpsBuild mpsNoxBuild mslcHostBuild mslcPdBuild
    nativeMesonToolsDir nettleSharedBuild nghttp2Build onyx2dBuild openglFrameworkNoxBuild pangoBuild pangoNoxBuild
    pcmplayBuild pcre2Build pdMetalSurfaceBuild pdVirglShimBuild pddecorBuild pdresBuild pdsurfaceBuild
    screenshotBuild settingsBuild sharedMimeInfoBuild spirvCrossPdBuild sqliteBuild startupNotificationBuild
    systemFontsBuild systemInformationBuild tccBuild terminalBuild textEditorBuild thunarArm64 thunarBuild
    uigalleryBuild userlandBuild userlandNoxBuild utilityApp utilityAppBuilds venusTestsBuild venusTestsNoxBuild
    vteBuild vulkanLoaderBuild vulkanLoaderNoxBuild vulkanToolsBuild vulkanToolsNoxBuild waylandSessionBuild
    webAppBuild webkitgtkBuild wineBuild wineToolsBuild xcalcBuild xcbBuild xcbCursorBuild xcbImageBuild
    xcbKeysymsBuild xcbRenderUtilBuild xcbUtilBuild xcbWmBuild xcbXrmBuild xclockBuild xeyesBuild xfce4AppfinderArm64
    xfce4AppfinderBuild xfce4PanelArm64 xfce4PanelBuild xfce4SessionArm64 xfce4SessionBuild xfce4SettingsArm64
    xfce4SettingsBuild xfce4TerminalArm64 xfce4TerminalBuild xfceDesktop xfceDesktopArm64 xfconfArm64 xfconfBuild
    xfdesktopArm64 xfdesktopBuild xfwm4Arm64 xfwm4Build xinitBuild xkbcommonNoxBuild xkbcompBuild xkeyboardConfigBuild
    xlibBuild xlibLocaleBuild xmessageBuild xorgBuild xrandrBuild xrdbBuild xvfbBuild xvfbFontsBuild xvfbLibICEBuild
    xvfbLibSMBuild xvfbLibXauBuild xvfbLibXawBuild xvfbLibXcompositeBuild xvfbLibXcursorBuild xvfbLibXdamageBuild
    xvfbLibXdmcpBuild xvfbLibXextBuild xvfbLibXfixesBuild xvfbLibXfont2Build xvfbLibXiBuild xvfbLibXineramaBuild
    xvfbLibXkbfileBuild xvfbLibXmuBuild xvfbLibXpmBuild xvfbLibXpresentBuild xvfbLibXrandrBuild xvfbLibXrenderBuild
    xvfbLibXresBuild xvfbLibXtBuild xvfbLibXxf86vmBuild xvfbLibxcvtBuild xvfbPixmanBuild xvfbZlibBuild xwaylandBuild
    yajlBuild; }
