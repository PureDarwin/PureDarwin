# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# arm64.nix - the arm64 and armv6 builds (nix/arm64.nix) and their names.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) applicationservicesBuild arm64CrossToolchain armv6CrossToolchain asmjitSrc coreFoundationBuild
    coreServicesSource darwinCrossToolchain diskArbitrationSource exoArm64 fexWow64Build foundationSource
    frameworkCompatArm64Build garconArm64 hostOtoolBuild i3statusShimBuild icuCoreBuild iokitBuild iokitCFStaticBuild
    isDarwin kernelSource kextsOnlyArgs kextsOnlySource kextsSource launchctlBuild launchdBuild lib libSystemBuild
    libcxxDylibBuild libcxxabiDylibBuild libiconvBuild libobjcBuild libxfce4uiArm64 libxfce4utilArm64
    libxfce4windowingArm64 localeDataBuild mingwAarch64 mkPureDarwinBuild mkSystemConfigurationBuild nativeLd
    nativeMesonToolsDir ncursesBuild pdScope pkgs securitySource swiftRuntimeArm64Build symptomReporterBuild
    systemFontsBuild thunarArm64 tllistBuild userlandBuild userlandSource userlandSourceFor vteSrc waylandProtocolsBuild
    waylandScannerBuild waylandSessionBuild wineToolsBuild xfce4AppfinderArm64 xfce4PanelArm64 xfce4SessionArm64
    xfce4SettingsArm64 xfce4TerminalArm64 xfconfArm64 xfdesktopArm64 xfwm4Arm64 xkeyboardConfigBuild xlibLocaleBuild
    xnuHeadersArm64Build xvfbFontsBuild zshBuild;
  # arm64 cross-compiled package set. Split out to keep this file
  # focused on the x86 build and the shared plumbing both arches use.
  arm64 = import ../arm64.nix {
    inherit lib pkgs isDarwin pdScope;
    inherit kextsOnlySource xnuHeadersArm64Build kextsOnlyArgs;
    inherit arm64CrossToolchain;
    inherit armv6CrossToolchain;
    inherit coreFoundationBuild;
    inherit darwinCrossToolchain;
    inherit foundationSource;
    inherit hostOtoolBuild;
    inherit i3statusShimBuild;
    inherit tllistBuild;
    inherit localeDataBuild;
    inherit applicationservicesBuild systemFontsBuild waylandSessionBuild;
    inherit icuCoreBuild;
    inherit iokitBuild;
    inherit iokitCFStaticBuild;
    inherit kernelSource;
    inherit kextsSource;
    inherit launchctlBuild;
    inherit launchdBuild;
    inherit libSystemBuild;
    inherit libcxxDylibBuild;
    inherit libcxxabiDylibBuild;
    inherit libiconvBuild;
    inherit libobjcBuild;
    inherit mkPureDarwinBuild;
    inherit mkSystemConfigurationBuild;
    inherit symptomReporterBuild;
    inherit nativeLd;
    inherit nativeMesonToolsDir;
    inherit ncursesBuild;
    inherit coreServicesSource;
    inherit vteSrc;
    inherit asmjitSrc;
    inherit wineToolsBuild;
    inherit fexWow64Build;
    mingwAarch64Cc = mingwAarch64.cc;
    mingwArm64ecCc = mingwAarch64.arm64ecBin;
    inherit waylandScannerBuild;
    inherit waylandProtocolsBuild;
    inherit diskArbitrationSource;
    inherit securitySource;
    inherit userlandBuild;
    inherit userlandSource;
    inherit userlandSourceFor;
    inherit xkeyboardConfigBuild;
    inherit xlibLocaleBuild;
    inherit xvfbFontsBuild;
    inherit zshBuild;
    inherit xfconfArm64 libxfce4utilArm64 libxfce4uiArm64
      libxfce4windowingArm64 libwnckArm64Build garconArm64 exoArm64
      xfwm4Arm64 xfce4SessionArm64 xfce4PanelArm64 xfdesktopArm64
      xfce4AppfinderArm64 thunarArm64 xfce4SettingsArm64
      xfce4TerminalArm64;
  };
  inherit (arm64)
    elftransX86Arm64Build
    pdpolyglotArm64Build
    atspi2CoreArm64Build
    autoconfArm64Build
    automakeArm64Build
    cairoArm64Build
    cairoGobjectArm64Build
    curlArm64Build
    dbusArm64Build
    dilloArm64Build
    dmenuArm64Build
    fastfetchArm64Build
    fastfetchNoGLArm64Build
    vmprobeArm64Build
    panfrostprobeArm64Build
    fltkArm64Build
    foundationArm64Build
    fribidiArm64Build
    gdkPixbufArm64Build
    gitArm64Build
    gtk3Arm64Build
    harfbuzzArm64Build
    i3Arm64Build
    ioregArm64Build
    libXftArm64Build
    libcurlDylibArm64Build
    libcxxTestArm64Build
    libepoxyArm64Build
    libfontencArm64Build
    libutf8procArm64Build
    libzDylibArm64Build
    mesaArm64Build
    mesaDemosArm64Build
    migcomDarwinArm64Build
    openglFrameworkArm64Build
    opensshArm64Build
    pangoArm64Build
    pythonArm64Build
    securityArm64Build
    systemConfigurationArm64Build
    startupNotificationArm64Build
    xcalcArm64Build
    xcbArm64Build
    xcbCursorArm64Build
    xcbImageArm64Build
    xcbKeysymsArm64Build
    xcbRenderUtilArm64Build
    xcbUtilArm64Build
    xcbWmArm64Build
    xcbXrmArm64Build
    xclockArm64Build
    xeyesArm64Build
    xkbcommonArm64Build
    xkbcompArm64Build
    xlibArm64Build
    xmessageArm64Build
    xorgArm64Build
    xtermArm64Build
    xvfbArm64Build
    xvfbLibICEArm64Build
    xvfbLibSMArm64Build
    xvfbLibXauArm64Build
    xvfbLibXawArm64Build
    xvfbLibXcursorArm64Build
    xvfbLibXdmcpArm64Build
    xvfbLibXextArm64Build
    xvfbLibXfixesArm64Build
    xvfbLibXfont2Arm64Build
    xvfbLibXiArm64Build
    xvfbLibXkbfileArm64Build
    xvfbLibXmuArm64Build
    xvfbLibXpmArm64Build
    xvfbLibXrandrArm64Build
    xvfbLibXrenderArm64Build
    xvfbLibXtArm64Build
    xvfbLibxcvtArm64Build
    xvfbPixmanArm64Build
    pdVirglShimArm64Build
    hostOtoolArm64Build
    xkeyboardConfigArm64Build
    xlibLocaleArm64Build
    xvfbFontsArm64Build
    i3statusShimArm64Build
    libSystemArm64Build
    icuCoreArm64Build
    libcxxabiDylibArm64Build
    libcxxDylibArm64Build
    libobjcArm64Build
    coreFoundationArm64Build
    iokitArm64Build
    launchdArm64Build
    launchctlArm64Build
    mkArm64Build
    xvfbZlibArm64Build
    toyboxArm64Build
    pdadbdArm64Build
    mesaNouveauArm64Build
    pdgltriNouveauArm64Build
    tx1GlRootArm64Bundle
    tx1DesktopArm64Bundle
    xzArm64Build
    fileArm64Build
    opensslArm64Build
    sqliteArm64Build
    libjpegArm64Build
    libwebpArm64Build
    libgpgErrorArm64Build
    libgcryptArm64Build
    libtasn1Arm64Build
    nghttp2Arm64Build
    libpslArm64Build
    gettextArm64Build
    libxshmfenceSharedArm64Build
    nettleSharedArm64Build
    xvfbLibXineramaArm64Build
    xvfbLibXresArm64Build
    xvfbLibXcompositeArm64Build
    xvfbLibXdamageArm64Build
    xvfbLibXpresentArm64Build
    iceauthArm64Build
    xrandrArm64Build
    xrdbArm64Build
    xinitArm64Build
    coreServicesArm64Build
    iomediacheckArm64Build
    pdsurfaceArm64Build
    diskArbitrationArm64Build
    libcrocoArm64Build
    librsvgArm64Build
    gnutlsSharedArm64Build
    libsoupArm64Build
    vteArm64Build
    libwnckArm64Build
    llvmCrossArm64Build
    airjitdArm64Build
    compilerRtArm64Build
    wineArm64Build
    asmjitTestArm64Build
    gtkLayerShellArm64Build
    libgbmArm64Build
    jsoncArm64Build
    libX11SharedArm64Build
    libxcbSharedArm64Build
    libXauSharedArm64Build
    libXdmcpSharedArm64Build
    libXextSharedArm64Build
    libXrenderSharedArm64Build
    libXfixesSharedArm64Build
    libXiSharedArm64Build
    libXcursorSharedArm64Build
    libXrandrSharedArm64Build
    mesonArm64Build
    cmakeArm64Build
    ninjaArm64Build
    clangCrossArm64Build
    wlrootsArm64Build
    swayArm64Build
    libdrmArm64Build
    libdrmPdpvrArm64Build
    libdrmDriArm64Build
    mesaMsmArm64Build
    mesaPanfrostNativeTools
    mesaPanfrostArm64Build
    pdgltriPanfrostArm64Build
    pdglspinPanfrostArm64Build
    sun50iGlRootArm64Bundle
    sun50iDhcpArm64Bundle
    mesaAsahiArm64Build
    neuwldMsmArm64Build
    neuswcMsmArm64Build
    argonMsmArm64Bundle
    footArm64Build
    iosurfaceArm64Build
    gluMsmArm64Build
    onyx2dArm64Build
    coregraphicsArm64Build
    coretextArm64Build
    corevideoMsmArm64Build
    quartzcoreMsmArm64Build
    windowserverArm64Build
    appkitMsmArm64Build
    coredataArm64Build
    cocoaMsmArm64Build
    carbonArm64Build
    pddecorMsmArm64Build
    dockMsmArm64Build
    menubarMsmArm64Build
    terminalMsmArm64Build
    finderMsmArm64Build
    calculatorMsmArm64Build
    argonDesktopMsmArm64Bundle
    settingsMsmArm64Build
    systemInformationMsmArm64Build
    loginwindowMsmArm64Build
    argonDesktopSc8280xpArm64Packages
    pdgltriMsmArm64Build
    a690GlArm64Bundle
    a690VkArm64Bundle
    vulkanCtsArm64Build
    a690CtsArm64Bundle
    mesaPvrNativeToolsBuild
    mesaPowervrArm64Build
    vulkanLoaderArm64Build
    pdvktriArm64Build
    pdvkspinArm64Build
    pvrVulkanArm64
    pvrVulkanIpdArm64
    libdrmVirtgpuArm64Build
    mesaVenusArm64Build
    venusVulkanIpdArm64
    mesaPowervrX11Arm64Build
    vulkanLoaderX11Arm64Build
    vulkanToolsArm64Build
    x11PvrArm64
    xorgNoGlxArm64Build
    puredarwingopArm64Build
    xwaylandArm64Build
    libdisplayInfoArm64Build
    xvfbLibXxf86vmArm64Build
    waylandArm64Build
    bmakeArm64Build
    gnumakeArm64Build
    gnum4Arm64Build
    pkgconfArm64Build
    bisonArm64Build
    flexArm64Build
    xxdArm64Build
    nanoArm64Build
    libffiArm64Build
    expatArm64Build
    pcre2Arm64Build
    libevArm64Build
    libpngArm64Build
    freetype2Arm64Build
    fontconfigArm64Build
    libxml2Arm64Build
    yajlArm64Build
    glibArm64Build
    libiconvArm64Build
    ncursesArm64Build
    zshArm64Build
    userlandArm64Build
    kernelArm64Build
    kernelArm64VirtBuild
    kernelArm64VirtDebugBuild
    kernelArm64VirtAmpBuild
    kernelArm64T8010Build
    kernelArm64T8010DebugBuild
    kernelArm64S8000Build
    kernelArm64S8000DebugBuild
    kernelArm64T8103Build
    kernelArm64T8103DebugBuild
    kernelArm64Bcm2837Build
    kernelArm64Bcm2837DebugBuild
    kernelArm64Sun50iBuild
    kernelArm64Sun50iDebugBuild
    kernelArm64Sc8280xpBuild
    kernelArm64Sc8280xpDebugBuild
    kernelArm64Sdm670Build
    kernelArm64Sc7180DebugBuild
    kernelArm64X1e80100DebugBuild
    kernelArm64Virt4kDebugBuild
    compilerRtArmv6Build
    libSystemArmv6Build
    userlandArm32Bcm2835Build
    kextsArm64Build
    splitBaseSystemArm64VirtMinimal
    splitBaseSystemArm64VirtMinimalRelease
    splitBaseSystemArm64VirtUserland
    splitBaseSystemArm64Sc8280xp
    splitBaseSystemArm64VirtWayland
    imageExtraPackageSetArm64
    imageExtraPackagesArm64Nox
    imageExtraPackagesArm64Configd
    imageExtraPackagesArm64Sc8280xp
    imageExtraPackagesArm64VirtFull
    sudoArm64Build
    ;
  # The XFCE desktop is instantiated in this file (it needs both the
  # arm64 builds and the shared sources), so it is appended here rather
  # than inside arm64.nix where the rest of the list lives.
  imageExtraPackagesArm64 = arm64.imageExtraPackagesArm64 ++ [
    xfconfArm64 libxfce4utilArm64 libxfce4uiArm64 libxfce4windowingArm64
    garconArm64 exoArm64 xfwm4Arm64 xfdesktopArm64 thunarArm64
    # /usr/lib/swift and the Foundation path Xcode-built apps link
    swiftRuntimeArm64Build frameworkCompatArm64Build
    arm64.pdArm64.swiftSupplemental
    arm64.pdArm64.swiftFoundation
    arm64.pdArm64.swiftFoundationOverlay
  ];
in
{ inherit a690CtsArm64Bundle a690GlArm64Bundle a690VkArm64Bundle airjitdArm64Build appkitMsmArm64Build
    argonDesktopMsmArm64Bundle argonDesktopSc8280xpArm64Packages argonMsmArm64Bundle arm64 asmjitTestArm64Build
    atspi2CoreArm64Build autoconfArm64Build automakeArm64Build bisonArm64Build bmakeArm64Build cairoArm64Build
    cairoGobjectArm64Build calculatorMsmArm64Build carbonArm64Build clangCrossArm64Build cmakeArm64Build
    cocoaMsmArm64Build compilerRtArm64Build compilerRtArmv6Build coreFoundationArm64Build coreServicesArm64Build
    coredataArm64Build coregraphicsArm64Build coretextArm64Build corevideoMsmArm64Build curlArm64Build dbusArm64Build
    dilloArm64Build diskArbitrationArm64Build dmenuArm64Build dockMsmArm64Build expatArm64Build fastfetchArm64Build
    fastfetchNoGLArm64Build fileArm64Build finderMsmArm64Build flexArm64Build fltkArm64Build fontconfigArm64Build
    footArm64Build foundationArm64Build freetype2Arm64Build fribidiArm64Build gdkPixbufArm64Build gettextArm64Build
    gitArm64Build glibArm64Build gluMsmArm64Build gnum4Arm64Build gnumakeArm64Build gnutlsSharedArm64Build
    gtk3Arm64Build gtkLayerShellArm64Build harfbuzzArm64Build hostOtoolArm64Build i3Arm64Build i3statusShimArm64Build
    iceauthArm64Build icuCoreArm64Build imageExtraPackageSetArm64 imageExtraPackagesArm64
    imageExtraPackagesArm64Configd imageExtraPackagesArm64Nox imageExtraPackagesArm64Sc8280xp
    imageExtraPackagesArm64VirtFull iokitArm64Build iomediacheckArm64Build ioregArm64Build iosurfaceArm64Build
    jsoncArm64Build kernelArm64Bcm2837Build kernelArm64Bcm2837DebugBuild kernelArm64Build kernelArm64S8000Build
    kernelArm64S8000DebugBuild kernelArm64Sc8280xpBuild kernelArm64Sc8280xpDebugBuild kernelArm64Sdm670Build kernelArm64Sc7180DebugBuild
    kernelArm64Sun50iBuild kernelArm64Sun50iDebugBuild kernelArm64T8010Build kernelArm64T8010DebugBuild
    kernelArm64T8103Build kernelArm64T8103DebugBuild kernelArm64Virt4kDebugBuild kernelArm64VirtAmpBuild
    kernelArm64VirtBuild kernelArm64VirtDebugBuild kernelArm64X1e80100DebugBuild kextsArm64Build launchctlArm64Build
    launchdArm64Build libSystemArm64Build libSystemArmv6Build libX11SharedArm64Build libXauSharedArm64Build
    libXcursorSharedArm64Build libXdmcpSharedArm64Build libXextSharedArm64Build libXfixesSharedArm64Build
    libXftArm64Build libXiSharedArm64Build libXrandrSharedArm64Build libXrenderSharedArm64Build libcrocoArm64Build
    libcurlDylibArm64Build libcxxDylibArm64Build libcxxTestArm64Build libcxxabiDylibArm64Build
    libdisplayInfoArm64Build libdrmArm64Build libdrmDriArm64Build libdrmPdpvrArm64Build libdrmVirtgpuArm64Build
    libepoxyArm64Build libevArm64Build libffiArm64Build libfontencArm64Build libgbmArm64Build libgcryptArm64Build
    libgpgErrorArm64Build libiconvArm64Build libjpegArm64Build libobjcArm64Build libpngArm64Build libpslArm64Build
    librsvgArm64Build libsoupArm64Build libtasn1Arm64Build libutf8procArm64Build libwebpArm64Build libwnckArm64Build
    libxcbSharedArm64Build libxml2Arm64Build libxshmfenceSharedArm64Build libzDylibArm64Build llvmCrossArm64Build
    loginwindowMsmArm64Build menubarMsmArm64Build mesaArm64Build mesaAsahiArm64Build mesaDemosArm64Build
    mesaMsmArm64Build mesaNouveauArm64Build mesaPanfrostArm64Build mesaPanfrostNativeTools mesaPowervrArm64Build
    mesaPowervrX11Arm64Build mesaPvrNativeToolsBuild mesaVenusArm64Build mesonArm64Build migcomDarwinArm64Build
    mkArm64Build nanoArm64Build ncursesArm64Build nettleSharedArm64Build neuswcMsmArm64Build neuwldMsmArm64Build
    nghttp2Arm64Build ninjaArm64Build onyx2dArm64Build openglFrameworkArm64Build opensshArm64Build opensslArm64Build
    panfrostprobeArm64Build pangoArm64Build pcre2Arm64Build pdVirglShimArm64Build pdadbdArm64Build
    pddecorMsmArm64Build pdglspinPanfrostArm64Build pdgltriMsmArm64Build pdgltriNouveauArm64Build
    pdgltriPanfrostArm64Build elftransX86Arm64Build pdpolyglotArm64Build pdsurfaceArm64Build pdvkspinArm64Build pdvktriArm64Build
    pkgconfArm64Build puredarwingopArm64Build pvrVulkanArm64 pvrVulkanIpdArm64 pythonArm64Build
    quartzcoreMsmArm64Build securityArm64Build settingsMsmArm64Build splitBaseSystemArm64Sc8280xp
    splitBaseSystemArm64VirtMinimal splitBaseSystemArm64VirtMinimalRelease splitBaseSystemArm64VirtUserland
    splitBaseSystemArm64VirtWayland sqliteArm64Build startupNotificationArm64Build sudoArm64Build
    sun50iDhcpArm64Bundle sun50iGlRootArm64Bundle swayArm64Build systemConfigurationArm64Build
    systemInformationMsmArm64Build terminalMsmArm64Build toyboxArm64Build tx1DesktopArm64Bundle tx1GlRootArm64Bundle
    userlandArm32Bcm2835Build userlandArm64Build venusVulkanIpdArm64 vmprobeArm64Build vteArm64Build
    vulkanCtsArm64Build vulkanLoaderArm64Build vulkanLoaderX11Arm64Build vulkanToolsArm64Build waylandArm64Build
    windowserverArm64Build wineArm64Build wlrootsArm64Build x11PvrArm64 xcalcArm64Build xcbArm64Build
    xcbCursorArm64Build xcbImageArm64Build xcbKeysymsArm64Build xcbRenderUtilArm64Build xcbUtilArm64Build
    xcbWmArm64Build xcbXrmArm64Build xclockArm64Build xeyesArm64Build xinitArm64Build xkbcommonArm64Build
    xkbcompArm64Build xkeyboardConfigArm64Build xlibArm64Build xlibLocaleArm64Build xmessageArm64Build xorgArm64Build
    xorgNoGlxArm64Build xrandrArm64Build xrdbArm64Build xtermArm64Build xvfbArm64Build xvfbFontsArm64Build
    xvfbLibICEArm64Build xvfbLibSMArm64Build xvfbLibXauArm64Build xvfbLibXawArm64Build xvfbLibXcompositeArm64Build
    xvfbLibXcursorArm64Build xvfbLibXdamageArm64Build xvfbLibXdmcpArm64Build xvfbLibXextArm64Build
    xvfbLibXfixesArm64Build xvfbLibXfont2Arm64Build xvfbLibXiArm64Build xvfbLibXineramaArm64Build
    xvfbLibXkbfileArm64Build xvfbLibXmuArm64Build xvfbLibXpmArm64Build xvfbLibXpresentArm64Build
    xvfbLibXrandrArm64Build xvfbLibXrenderArm64Build xvfbLibXresArm64Build xvfbLibXtArm64Build
    xvfbLibXxf86vmArm64Build xvfbLibxcvtArm64Build xvfbPixmanArm64Build xvfbZlibArm64Build xwaylandArm64Build
    xxdArm64Build xzArm64Build yajlArm64Build zshArm64Build; }
