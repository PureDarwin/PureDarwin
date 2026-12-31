# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# images.nix - riscv64, the image contents (nix/image-contents.nix), the probe and arm64 package sets.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) a690CtsArm64Bundle a690GlArm64Bundle a690VkArm64Bundle activityBuild airjitdArm64Build akffTestBuild
    appFrameworksBuild appkitBuild appkitMsmArm64Build applicationservicesBuild argonDesktopMsmArm64Bundle
    argonDesktopSc8280xpArm64Packages argonGfxTestBuild argonMsmArm64Bundle arm64 arm64CrossToolchain
    asmjitTestArm64Build asmjitTestBuild atspi2CoreArm64Build audiotoolboxBuild autoconfArm64Build automakeArm64Build
    bisonArm64Build bmakeArm64Build cabextractBuild cairoArm64Build cairoGobjectArm64Build calculatorBuild
    calculatorMsmArm64Build carbonBuild certificatesBundleBuild cgFfTestsBuild clangCrossArm64Build clangCrossBuild
    cmakeArm64Build cocoaBuild cocoaMsmArm64Build compilerRtArm64Build compilerRtArmv6Build compilerRtBuild
    compilerRtRiscv64Build compilerRtRiscv64Kernel coreFoundationArm64Build coreFoundationBuild coreServicesArm64Build
    coreServicesBuild coreaudiodBuild coregraphicsArm64Build coretextArm64Build corevideoBuild curlArm64Build
    darwinCrossToolchain dbusArm64Build dilloArm64Build diskArbitrationArm64Build diskArbitrationBuild disksBuild
    dmenuArm64Build dockBuild dockMsmArm64Build drmMsmArm64Build drmNouveauArm64Build drmPanfrostArm64Build
    dsymutilBuild dtbSc8280xpX13s dtbTegra210P2371_2180 dxvkBuild elfaotBuild elfaotDarwinBuild elftransBuild
    elftransStageBuild exoArm64 exoBuild expatArm64Build fastfetchArm64Build fastfetchNoGLArm64Build fexWow64Build
    fileArm64Build finderBuild finderMsmArm64Build flexArm64Build fltkArm64Build fontconfigArm64Build footArm64Build
    foundationArm64Build foundationSource frameworkCompatArm64Build frameworkCompatBuild frameworksFfTestsBuild
    freetype2Arm64Build freetype2Build fribidiArm64Build garconArm64 garconBuild gdkPixbufArm64Build gettextArm64Build
    gettextBuild gitArm64Build glfwPdBuild glibArm64Build glibNetworkingBuild gnum4Arm64Build gnumakeArm64Build
    gnutlsSharedArm64Build gnutlsSharedBuild gpuDefaultPackages gtk3Arm64Build gtk3NoxBuild gtkLayerShellArm64Build
    harfbuzzArm64Build i3Arm64Build i3statusShimArm64Build iceauthArm64Build icuCoreArm64Build icuCoreBuild
    imageExtraPackagesArm64 imageExtraPackagesArm64Configd imageExtraPackagesArm64Nox imageExtraPackagesArm64Sc8280xp
    imageExtraPackagesArm64VirtFull imageViewerBuild installerBuild iographicsBuild iokitArm64Build iokitBuild
    iokitCFStaticBuild iomediacheckArm64Build iomediacheckBuild ioregArm64Build iosurfaceBuild iosurfaceTestsBuild
    isDarwin jsoncArm64Build kc-tools kcGpuBuild kcToolsGuestBuild kernelArm64Bcm2837Build
    kernelArm64Bcm2837DebugBuild kernelArm64Build kernelArm64S8000Build kernelArm64S8000DebugBuild
    kernelArm64Sc8280xpBuild kernelArm64Sc8280xpDebugBuild kernelArm64Sdm670Build kernelArm64Sun50iBuild
    kernelArm64Sun50iDebugBuild kernelArm64T8010Build kernelArm64T8010DebugBuild kernelArm64T8103Build
    kernelArm64T8103DebugBuild kernelArm64Virt4kDebugBuild kernelArm64VirtAmpBuild kernelArm64VirtBuild
    kernelArm64VirtDebugBuild kernelArm64X1e80100DebugBuild kernelBuild kernelDebugBuild kernelDsymBuild kernelSource
    kextsArm64Build kextsBuild kextsSource launchctlBuild launchdBuild lib libSystemArm64Build libSystemArmv6Build
    libSystemBuild libX11SharedBuild libXauSharedBuild libXcursorSharedBuild libXdmcpSharedBuild libXextSharedBuild
    libXfixesSharedBuild libXftArm64Build libXiSharedBuild libXrandrSharedBuild libXrenderSharedBuild
    libXxf86vmSharedBuild libcrocoArm64Build libcurlDylibArm64Build libcxxDylibArm64Build libcxxDylibBuild
    libcxxTestArm64Build libcxxabiDylibArm64Build libcxxabiDylibBuild libdisplayInfoArm64Build libdrmArm64Build
    libdrmDriArm64Build libdrmPdpvrArm64Build libdrmVirtgpuArm64Build libdrmVirtgpuBuild libepoxyArm64Build
    libevArm64Build libffiArm64Build libfontencArm64Build libgbmArm64Build libgcryptArm64Build libgcryptBuild
    libgpgErrorArm64Build libgpgErrorBuild libiconvArm64Build libiconvBuild libjpegArm64Build libjpegBuild
    libobjcArm64Build libobjcBuild libpngArm64Build libpslArm64Build libpslBuild librsvgArm64Build libsoupArm64Build
    libsoupBuild libtasn1Arm64Build libtasn1Build libutf8procArm64Build libwebpArm64Build libwebpBuild
    libwnckArm64Build libxcbSharedBuild libxfce4uiArm64 libxfce4uiBuild libxfce4utilArm64 libxfce4utilBuild
    libxfce4windowingArm64 libxfce4windowingBuild libxml2Arm64Build libxshmfenceSharedArm64Build
    libxshmfenceSharedBuild libzDylibArm64Build llvmCrossArm64Build llvmCrossBuild llvmRiscvMachO loginwindowBuild
    logsBuild menubarBuild menubarMsmArm64Build mesaArm64Build mesaAsahiArm64Build mesaDemosArm64Build mesaGpuBuild
    mesaMsmArm64Build mesaNouveauArm64Build mesaPanfrostArm64Build mesaPowervrArm64Build mesaPowervrX11Arm64Build
    mesaPvrNativeToolsBuild mesaVenusArm64Build mesaVenusBuild mesaVenusWaylandBuild mesaVenusWsiBuild mesonArm64Build
    metalAppleSamplesBuild metalAppleSamplesNoxBuild metalObjcPdBuild metalObjcPdNoxBuild metalPdBuild
    migcomDarwinArm64Build migcomDarwinBuild mingwAarch64 minibrowserAppBuild mkPureDarwinBuild mpsBuild mslcHostBuild
    mslcPdBuild nanoArm64Build nativeLd nativeMigcom ncursesArm64Build ncursesBuild nettleSharedArm64Build
    nettleSharedBuild neuswcBuild neuswcMsmArm64Build neuwldBuild nghttp2Arm64Build nghttp2Build ninjaArm64Build
    nixPortPackages nouveauFirmwareGm20b onyx2dArm64Build openglFrameworkArm64Build openglFrameworkNoxBuild
    opensshArm64Build opensslArm64Build panfrostprobeArm64Build pangoArm64Build pcmplayBuild pcre2Arm64Build pd
    pdCacheBuilder pdMetalSurfaceBuild pdVirglShimArm64Build pdadbdArm64Build pddecorBuild pddecorMsmArm64Build
    pdgltriMsmArm64Build pdgltriNouveauArm64Build pdgltriPanfrostArm64Build elftransX86Arm64Build pdpolyglotArm64Build pdsurfaceArm64Build
    pdvkspinArm64Build pdvktriArm64Build pkgconfArm64Build pkgs protocolBufferBuild puredarwingopArm64Build
    pvrVulkanArm64 pvrVulkanIpdArm64 pythonArm64Build quartzcoreBuild quartzcoreMsmArm64Build riscv64CrossToolchain
    screenshotBuild securityArm64Build settingsBuild sharedMimeInfoBuild splitBaseSystemArm64Sc8280xp
    splitBaseSystemArm64VirtMinimal splitBaseSystemArm64VirtMinimalRelease splitBaseSystemArm64VirtUserland
    splitBaseSystemArm64VirtWayland sqliteArm64Build sqliteBuild startupNotificationArm64Build sudoArm64Build
    sun50iDhcpArm64Bundle sun50iGlRootArm64Bundle swayArm64Build swiftRuntimeArm64Build swiftRuntimeBuild
    swiftToolchain symptomReporterBuild system systemConfigurationArm64Build systemInformationBuild
    tegra210XusbFirmware terminalBuild terminalMsmArm64Build textEditorBuild thunarArm64 thunarBuild toyboxArm64Build
    tx1DesktopArm64Bundle tx1GlRootArm64Bundle uigalleryBuild userlandArm32Bcm2835Build userlandArm64Build
    userlandBuild utilityAppBuilds venusTestsBuild venusVulkanIpdArm64 vmprobeArm64Build vteArm64Build
    vulkanCtsArm64Build vulkanLoaderArm64Build vulkanLoaderBuild vulkanLoaderX11Arm64Build vulkanToolsArm64Build
    vulkanToolsBuild waylandArm64Build waylandSessionBuild webAppBuild webkitgtkBuild windowserverArm64Build
    windowserverBuild wineArm64Build wineBuild wineToolsBuild winetricksBuild wirelessDiagnosticsBuild
    wlrootsArm64Build x11PvrArm64 xcalcArm64Build xcbArm64Build xcbCursorArm64Build xcbImageArm64Build
    xcbKeysymsArm64Build xcbRenderUtilArm64Build xcbUtilArm64Build xcbWmArm64Build xcbXrmArm64Build xclockArm64Build
    xeyesArm64Build xfce4AppfinderArm64 xfce4AppfinderBuild xfce4PanelArm64 xfce4PanelBuild xfce4SessionArm64
    xfce4SessionBuild xfce4SettingsArm64 xfce4SettingsBuild xfce4TerminalArm64 xfce4TerminalBuild xfconfArm64
    xfconfBuild xfdesktopArm64 xfdesktopBuild xfwm4Arm64 xfwm4Build xinitArm64Build xkbcommonArm64Build
    xkbcompArm64Build xkeyboardConfigArm64Build xlibArm64Build xlibLocaleArm64Build xmessageArm64Build xnu-loader
    xnuHeadersArm64Build xnuHeadersBuild xorgArm64Build xorgNoGlxArm64Build xrandrArm64Build xrandrBuild
    xrdbArm64Build xtermArm64Build xvfbArm64Build xvfbFontsArm64Build xvfbLibICEArm64Build xvfbLibSMArm64Build
    xvfbLibXauArm64Build xvfbLibXawArm64Build xvfbLibXcompositeArm64Build xvfbLibXcursorArm64Build
    xvfbLibXdamageArm64Build xvfbLibXdmcpArm64Build xvfbLibXextArm64Build xvfbLibXfixesArm64Build
    xvfbLibXfont2Arm64Build xvfbLibXiArm64Build xvfbLibXineramaArm64Build xvfbLibXkbfileArm64Build
    xvfbLibXmuArm64Build xvfbLibXpmArm64Build xvfbLibXpresentArm64Build xvfbLibXrandrArm64Build
    xvfbLibXrenderArm64Build xvfbLibXresArm64Build xvfbLibXtArm64Build xvfbLibXxf86vmArm64Build xvfbLibxcvtArm64Build
    xvfbPixmanArm64Build xvfbZlibArm64Build xwaylandArm64Build xxdArm64Build xxdBuild xzArm64Build yajlArm64Build
    zshArm64Build zshBuild;
  # riscv64 kernel, kexts and kernel collection (see nix/riscv64.nix)
  riscv64 = import ../riscv64.nix {
    inherit lib pkgs mkPureDarwinBuild kernelSource kextsSource;
    inherit riscv64CrossToolchain compilerRtRiscv64Kernel compilerRtRiscv64Build libSystemBuild;
    inherit icuCoreBuild libcxxabiDylibBuild libcxxDylibBuild libobjcBuild;
    inherit nativeLd foundationSource coreFoundationBuild iokitCFStaticBuild iokitBuild;
    inherit launchdBuild launchctlBuild userlandBuild libiconvBuild ncursesBuild zshBuild;
    inherit (s) mkSystemConfigurationBuild securitySource symptomReporterBuild;
    xnuLoaderRiscv64 = xnu-loader.packages.${system}.kernel-riscv64 or null;
    kcTools = kc-tools.packages.${system}.default;
  };
  # Image contents (see nix/image-contents.nix).
  imageContents = import ../image-contents.nix {
    pd = pd.x86_64;
    pdArm64 = arm64.pdArm64;
    inherit
      kcGpuBuild gpuDefaultPackages;
    tegra210Dtb = dtbTegra210P2371_2180;
    x13sDtb = dtbSc8280xpX13s;
    mesaDefaultBuild = mesaGpuBuild;
    inherit pdCacheBuilder;
    elftransArm64Build = arm64.pdArm64.elftrans;
    pdpolyglotA64Build = s.pdpolyglotA64Packages.pdpolyglot-a64-desktop.override { installTests = false; };
    inherit (arm64) withBoardLadybirdArm64;
    inherit
      utilityAppBuilds nixPortPackages darwinCrossToolchain exoBuild llvmCrossBuild mesaVenusWaylandBuild garconBuild imageExtraPackagesArm64 imageExtraPackagesArm64Nox imageExtraPackagesArm64Configd imageExtraPackagesArm64Sc8280xp imageExtraPackagesArm64VirtFull sudoArm64Build iographicsBuild asmjitTestArm64Build elftransX86Arm64Build pdpolyglotArm64Build isDarwin kc-tools kernelArm64Build kernelArm64VirtBuild kernelArm64VirtDebugBuild kernelArm64VirtAmpBuild kernelArm64T8010Build kernelArm64T8010DebugBuild kernelArm64S8000Build kernelArm64S8000DebugBuild kernelArm64T8103Build kernelArm64T8103DebugBuild kernelArm64Bcm2837Build kernelArm64Bcm2837DebugBuild kernelArm64Sun50iBuild kernelArm64Sun50iDebugBuild kernelArm64Sc8280xpBuild kernelArm64Sc8280xpDebugBuild kernelArm64Sdm670Build kernelArm64X1e80100DebugBuild kernelArm64Virt4kDebugBuild compilerRtArmv6Build kernelBuild kernelDebugBuild kernelDsymBuild kernelSource kextsArm64Build drmMsmArm64Build a690GlArm64Bundle a690VkArm64Bundle vulkanCtsArm64Build a690CtsArm64Bundle argonMsmArm64Bundle argonDesktopMsmArm64Bundle argonDesktopSc8280xpArm64Packages drmPanfrostArm64Build kextsBuild drmNouveauArm64Build nouveauFirmwareGm20b tegra210XusbFirmware tx1GlRootArm64Bundle tx1DesktopArm64Bundle pdadbdArm64Build lib libiconvArm64Build libxfce4uiBuild libxfce4utilBuild libxfce4windowingBuild migcomDarwinBuild mkPureDarwinBuild clangCrossBuild dsymutilBuild kcToolsGuestBuild nativeLd pkgs splitBaseSystemArm64VirtMinimal splitBaseSystemArm64VirtMinimalRelease splitBaseSystemArm64Sc8280xp splitBaseSystemArm64VirtUserland splitBaseSystemArm64VirtWayland system fastfetchNoGLArm64Build foundationArm64Build vmprobeArm64Build panfrostprobeArm64Build sun50iGlRootArm64Bundle sun50iDhcpArm64Bundle toyboxArm64Build thunarBuild xfce4AppfinderBuild xfce4PanelBuild xfce4SessionBuild xfce4SettingsBuild xfce4TerminalBuild xfconfBuild xfdesktopBuild xfwm4Build xnu-loader xnuHeadersBuild xnuHeadersArm64Build xxdBuild zshArm64Build;
  };
  inherit (imageContents)
    fullBuild
    splitBaseSystem
    splitBaseSystemStripped
    splitBaseSystemMinimal
    imageExtraPackageSet
    commonPackages
    linuxPackages
    linuxApps
    ;
  # Investigative builds, not image contents.
  probePackages = {
    # Cross toolchain, exposed so out-of-tree flakes (e.g. checkm8-tools'
    # PongoOS build) can link Mach-O with the real cctools ld64.
    arm64-cross-toolchain = arm64CrossToolchain;
    # riscv mach-o: clang with the mach-o writer, and a bare-metal image linked by ld64
    llvm-riscv-macho = llvmRiscvMachO.clang-unwrapped;
    riscv64-cross-toolchain = riscv64CrossToolchain;
    compiler-rt-riscv64-kernel = compilerRtRiscv64Kernel;
    compiler-rt-riscv64 = compilerRtRiscv64Build;
    kernel-riscv64-virt-debug = riscv64.kernelRiscv64VirtDebugBuild;
    kexts-riscv64 = riscv64.kextsRiscv64Build;
    kc-riscv64-virt-debug = riscv64.kcRiscv64VirtDebugBuild;
    libsystem-riscv64 = riscv64.libSystemRiscv64Build;
    icucore-riscv64 = riscv64.icuCoreRiscv64Build;
    libcxxabi-dylib-riscv64 = riscv64.libcxxabiDylibRiscv64Build;
    libcxx-dylib-riscv64 = riscv64.libcxxDylibRiscv64Build;
    libobjc-riscv64 = riscv64.libobjcRiscv64Build;
    corefoundation-riscv64 = riscv64.coreFoundationRiscv64Build;
    foundation-riscv64 = riscv64.foundationRiscv64Build;
    iokit-riscv64 = riscv64.iokitRiscv64Build;
    launchd-riscv64 = riscv64.launchdRiscv64Build;
    launchctl-riscv64 = riscv64.launchctlRiscv64Build;
    userland-riscv64 = riscv64.userlandRiscv64Build;
    zsh-riscv64 = riscv64.zshRiscv64Build;
    toybox-riscv64 = riscv64.toyboxRiscv64Build;
    fastfetch-riscv64 = riscv64.fastfetchRiscv64Build;
    basesystem-riscv64-virt-minimal = riscv64.splitBaseSystemRiscv64VirtMinimal;
    image-riscv64-virt-minimal = riscv64.imageRiscv64VirtMinimalBuild;
    initrd-riscv64-virt = riscv64.initrdRiscv64VirtBuild;
    riscv64-virt-runner = riscv64.runRiscv64Virt;
    riscv64-macho-hello = pkgs.callPackage ../pkgs/toolchain/riscv64-macho-hello.nix {
      inherit llvmRiscvMachO nativeLd;
    };
    riscv64-macho-ctz-test = pkgs.callPackage ../pkgs/toolchain/riscv64-macho-ctz-test.nix {
      inherit llvmRiscvMachO nativeLd;
    };
    riscv64-macho-userland-test = pkgs.callPackage ../pkgs/toolchain/riscv64-macho-userland-test.nix {
      inherit llvmRiscvMachO nativeLd;
    };
    riscv64-macho-pcrel-test = pkgs.callPackage ../pkgs/toolchain/riscv64-macho-pcrel-test.nix {
      inherit llvmRiscvMachO nativeLd;
    };
    riscv64-macho-libcalls-test = pkgs.callPackage ../pkgs/toolchain/riscv64-macho-libcalls-test.nix {
      inherit llvmRiscvMachO nativeLd;
      libSystem = riscv64.libSystemRiscv64Build;
    };
    darwin-cross-toolchain = darwinCrossToolchain;
    native-ld = nativeLd;
    pd-cache-builder = pdCacheBuilder;
    libsystem = libSystemBuild;
    libcxxabi-dylib = libcxxabiDylibBuild;
    libcxx-dylib = libcxxDylibBuild;
    libobjc = libobjcBuild;
    icucore = icuCoreBuild;
    coreservices = coreServicesBuild;
    wine-tools = wineToolsBuild;
    wine-macos = wineBuild.override { stockMac = true; };
    libX11-shared = libX11SharedBuild;
    libxcb-shared = libxcbSharedBuild;
    libXau-shared = libXauSharedBuild;
    libXdmcp-shared = libXdmcpSharedBuild;
    libXext-shared = libXextSharedBuild;
    libXrender-shared = libXrenderSharedBuild;
    libXfixes-shared = libXfixesSharedBuild;
    libXi-shared = libXiSharedBuild;
    libXcursor-shared = libXcursorSharedBuild;
    libXrandr-shared = libXrandrSharedBuild;
    libXxf86vm-shared = libXxf86vmSharedBuild;
    nettle-shared = nettleSharedBuild;
    gnutls-shared = gnutlsSharedBuild;
    libxshmfence-shared = libxshmfenceSharedBuild;
    xrandr = xrandrBuild;
    vulkan-loader = vulkanLoaderBuild;
    vulkan-tools = vulkanToolsBuild;
    llvm-cross = llvmCrossBuild;
    compiler-rt = compilerRtBuild;
    debugserver = pkgs.callPackage ../pkgs/apps/debugserver.nix {
      inherit darwinCrossToolchain nativeLd nativeMigcom;
      libSystem = libSystemBuild;
      libcxxDylib = libcxxDylibBuild;
      libcxxabiDylib = libcxxabiDylibBuild;
      corefoundation = coreFoundationBuild;
      clang = pkgs.llvmPackages_21.clang-unwrapped;
      llvmSrc = pkgs.llvmPackages_21.libllvm.monorepoSrc;
      llvmVersion = pkgs.llvmPackages_21.llvm.version;
    };
    mingw-aarch64-cc = mingwAarch64.cc;
    mingw-arm64ec-cc = mingwAarch64.arm64ecCc;
    fex-wow64 = fexWow64Build;
    mingw-aarch64-crt = mingwAarch64.mingw;
    asmjit-test = asmjitTestBuild;
    elftrans = elftransBuild;
    elftrans-stage = elftransStageBuild;
    elfaot = elfaotBuild;
    elfaot-darwin = elfaotDarwinBuild;
    clang = clangCrossBuild;
    kc-tools-guest = kcToolsGuestBuild;
    libgpg-error = libgpgErrorBuild;
    libgcrypt = libgcryptBuild;
    libjpeg = libjpegBuild;
    libwebp = libwebpBuild;
    nghttp2 = nghttp2Build;
    libpsl = libpslBuild;
    libsoup = libsoupBuild;
    webkitgtk = webkitgtkBuild;
    gettext = gettextBuild;
    libtasn1 = libtasn1Build;
    sqlite = sqliteBuild;
    glib-networking = glibNetworkingBuild;
    freetype-shared = freetype2Build;
    neuwld = neuwldBuild;
    neuswc = neuswcBuild;
    quartzcore = quartzcoreBuild;
    corevideo = corevideoBuild;
    applicationservices = applicationservicesBuild;
    windowserver = windowserverBuild;
    appkit = appkitBuild;
    terminal = terminalBuild;
    menubar = menubarBuild;
    dock = dockBuild;
    finder = finderBuild;
    system-information = systemInformationBuild;
    calculator = calculatorBuild;
    text-editor = textEditorBuild;
    activity = activityBuild;
    logs = logsBuild;
    image-viewer = imageViewerBuild;
    screenshot = screenshotBuild;
    disks = disksBuild;
    installer = installerBuild;
    pddecor = pddecorBuild;
    settings = settingsBuild;
    loginwindow = loginwindowBuild;
    argon-session = waylandSessionBuild;
  };
  arm64Packages = {
    libSystem-armv6 = arm64.libSystemArmv6Build;
    libsystem-arm64 = arm64.libSystemArm64Build;
    userland-arm32-bcm2835 = arm64.userlandArm32Bcm2835Build;
    libsystem-armv6 = arm64.libSystemArmv6Build;
    libobjc-armv6 = arm64.libobjcArmv6Build;
    libcxxabi-armv6 = arm64.libcxxabiDylibArmv6Build;
    libcxx-armv6 = arm64.libcxxDylibArmv6Build;
    icu-armv6 = arm64.icuCoreArmv6Build;
    corefoundation-armv6 = arm64.coreFoundationArmv6Build;
    iokit-armv6 = arm64.iokitArmv6Build;
    launchd-armv6 = arm64.launchdArmv6Build;
    compiler-rt-armv6 = arm64.compilerRtArmv6Build;
    zlib-arm64 = xvfbZlibArm64Build;
    toybox-arm64 = toyboxArm64Build;
    pdadbd-arm64 = pdadbdArm64Build;
    xz-arm64 = xzArm64Build;
    file-arm64 = fileArm64Build;
    openssl-arm64 = opensslArm64Build;
    sqlite-arm64 = sqliteArm64Build;
    libjpeg-arm64 = libjpegArm64Build;
    libwebp-arm64 = libwebpArm64Build;
    libgpg-error-arm64 = libgpgErrorArm64Build;
    libgcrypt-arm64 = libgcryptArm64Build;
    libtasn1-arm64 = libtasn1Arm64Build;
    nghttp2-arm64 = nghttp2Arm64Build;
    libpsl-arm64 = libpslArm64Build;
    gettext-arm64 = gettextArm64Build;
    libxshmfence-arm64 = libxshmfenceSharedArm64Build;
    nettle-arm64 = nettleSharedArm64Build;
    libXinerama-arm64 = xvfbLibXineramaArm64Build;
    libXres-arm64 = xvfbLibXresArm64Build;
    libXcomposite-arm64 = xvfbLibXcompositeArm64Build;
    libXdamage-arm64 = xvfbLibXdamageArm64Build;
    libXpresent-arm64 = xvfbLibXpresentArm64Build;
    iceauth-arm64 = iceauthArm64Build;
    xrandr-arm64 = xrandrArm64Build;
    xrdb-arm64 = xrdbArm64Build;
    xinit-arm64 = xinitArm64Build;
    coreServices-arm64 = coreServicesArm64Build;
    iomediacheck-arm64 = iomediacheckArm64Build;
    pdsurface-arm64 = pdsurfaceArm64Build;
    diskArbitration-arm64 = diskArbitrationArm64Build;
    libcroco-arm64 = libcrocoArm64Build;
    librsvg-arm64 = librsvgArm64Build;
    gnutls-arm64 = gnutlsSharedArm64Build;
    libsoup-arm64 = libsoupArm64Build;
    vte-arm64 = vteArm64Build;
    libwnck-arm64 = libwnckArm64Build;
    llvm-arm64 = llvmCrossArm64Build;
    airjitd = airjitdArm64Build;
    air2spv = pkgs.callPackage ../pkgs/gpu/air2spv.nix { };
    metal-window = pkgs.callPackage ../pkgs/gpu/metal-window.nix {
      mslc = pkgs.callPackage ../pkgs/gpu/mslc.nix { };
    };
    indium-pd = pkgs.callPackage ../pkgs/gpu/indium-pd.nix { };
    compiler-rt-arm64 = compilerRtArm64Build;
    wine-arm64 = wineArm64Build;
    asmjit-test-arm64 = asmjitTestArm64Build;
    gtkLayerShell-arm64 = gtkLayerShellArm64Build;
    libgbm-arm64 = libgbmArm64Build;
    jsonc-arm64 = jsoncArm64Build;
    meson-arm64 = mesonArm64Build;
    cmake-arm64 = cmakeArm64Build;
    ninja-arm64 = ninjaArm64Build;
    clang-arm64 = clangCrossArm64Build;
    wlroots-arm64 = wlrootsArm64Build;
    sway-arm64 = swayArm64Build;
    libdrm-arm64 = libdrmArm64Build;
    libdrm-dri-arm64 = libdrmDriArm64Build;
    libdrm-pdpvr-arm64 = libdrmPdpvrArm64Build;
    libdrm-virtgpu = libdrmVirtgpuBuild;
    mesa-venus = mesaVenusBuild;
    venus-tests = venusTestsBuild;
    mesa-venus-wsi = mesaVenusWsiBuild;
    mesa-venus-wayland = mesaVenusWaylandBuild;
    glfw-pd = glfwPdBuild;
    metal-pd = metalPdBuild;
    metal-objc = metalObjcPdBuild;
    # the Wayland images' Metal.framework, so it can be built and injected on its own
    metal-objc-nox = metalObjcPdNoxBuild;
    mslc-pd = mslcPdBuild;
    mslc = mslcHostBuild;
    uigallery = uigalleryBuild;
    opengl-framework-nox = openglFrameworkNoxBuild;
    mps = mpsBuild;
    metal-apple-samples = metalAppleSamplesBuild;
    metal-apple-samples-nox = metalAppleSamplesNoxBuild;
    framework-compat = frameworkCompatBuild;
    cocoa = cocoaBuild;
    app-frameworks = appFrameworksBuild;
    certificates-bundle = certificatesBundleBuild;
    frameworks-ff-tests = frameworksFfTestsBuild;
    cg-ff-tests = cgFfTestsBuild;
    audiotoolbox = audiotoolboxBuild;
    pcmplay = pcmplayBuild;
    pd-metal-surface = pdMetalSurfaceBuild;
    cabextract = cabextractBuild;
    winetricks = winetricksBuild;
    dxvk = dxvkBuild;
    coreaudiod = coreaudiodBuild;
    carbon = carbonBuild;
    akff-test = akffTestBuild;
    argon-gfx-test = argonGfxTestBuild;
    iosurface = iosurfaceBuild;
    iosurface-tests = iosurfaceTestsBuild;
    mesa-pvr-native-tools = mesaPvrNativeToolsBuild;
    mesa-powervr-arm64 = mesaPowervrArm64Build;
    mesa-msm-arm64 = mesaMsmArm64Build;
    a690-vk-arm64 = a690VkArm64Bundle;
    mesa-asahi-arm64 = mesaAsahiArm64Build;
    neuswc-msm-arm64 = neuswcMsmArm64Build;
    argon-msm-arm64 = argonMsmArm64Bundle;
    foot-arm64 = footArm64Build;
    onyx2d-arm64 = onyx2dArm64Build;
    coregraphics-arm64 = coregraphicsArm64Build;
    coretext-arm64 = coretextArm64Build;
    quartzcore-msm-arm64 = quartzcoreMsmArm64Build;
    windowserver-arm64 = windowserverArm64Build;
    appkit-msm-arm64 = appkitMsmArm64Build;
    cocoa-msm-arm64 = cocoaMsmArm64Build;
    terminal-msm-arm64 = terminalMsmArm64Build;
    dock-msm-arm64 = dockMsmArm64Build;
    menubar-msm-arm64 = menubarMsmArm64Build;
    pddecor-msm-arm64 = pddecorMsmArm64Build;
    finder-msm-arm64 = finderMsmArm64Build;
    calculator-msm-arm64 = calculatorMsmArm64Build;
    argon-desktop-msm-arm64 = argonDesktopMsmArm64Bundle;
    pdgltri-msm-arm64 = pdgltriMsmArm64Build;
    mesa-panfrost-arm64 = mesaPanfrostArm64Build;
    pdgltri-panfrost-arm64 = pdgltriPanfrostArm64Build;
    mesa-nouveau-arm64 = mesaNouveauArm64Build;
    pdgltri-nouveau-arm64 = pdgltriNouveauArm64Build;
    vulkan-loader-arm64 = vulkanLoaderArm64Build;
    pdvktri-arm64 = pdvktriArm64Build;
    pdvkspin-arm64 = pdvkspinArm64Build;
    pvr-vulkan-arm64 = pvrVulkanArm64;
    pvr-vulkan-ipd-arm64 = pvrVulkanIpdArm64;
    libdrm-virtgpu-arm64 = libdrmVirtgpuArm64Build;
    mesa-venus-arm64 = mesaVenusArm64Build;
    venus-vulkan-ipd-arm64 = venusVulkanIpdArm64;
    mesa-powervr-x11-arm64 = mesaPowervrX11Arm64Build;
    vulkan-loader-x11-arm64 = vulkanLoaderX11Arm64Build;
    vulkan-tools-arm64 = vulkanToolsArm64Build;
    x11-pvr-arm64 = x11PvrArm64;
    xorg-noglx-arm64 = xorgNoGlxArm64Build;
    puredarwingop-arm64 = puredarwingopArm64Build;
    xwayland-arm64 = xwaylandArm64Build;
    libdisplayInfo-arm64 = libdisplayInfoArm64Build;
    libXxf86vm-arm64 = xvfbLibXxf86vmArm64Build;
    wayland-arm64 = waylandArm64Build;
    xfconf-arm64 = xfconfArm64;
    libxfce4util-arm64 = libxfce4utilArm64;
    libxfce4ui-arm64 = libxfce4uiArm64;
    xfwm4-arm64 = xfwm4Arm64;
    libxfce4windowing-arm64 = libxfce4windowingArm64;
    garcon-arm64 = garconArm64;
    exo-arm64 = exoArm64;
    xfce4Session-arm64 = xfce4SessionArm64;
    xfce4Panel-arm64 = xfce4PanelArm64;
    xfdesktop-arm64 = xfdesktopArm64;
    xfce4Terminal-arm64 = xfce4TerminalArm64;
    xfce4Settings-arm64 = xfce4SettingsArm64;
    xfce4Appfinder-arm64 = xfce4AppfinderArm64;
    thunar-arm64 = thunarArm64;
    ncurses-arm64 = ncursesArm64Build;
    libiconv-arm64 = libiconvArm64Build;
    zsh-arm64 = zshArm64Build;
    bmake-arm64 = bmakeArm64Build;
    gnumake-arm64 = gnumakeArm64Build;
    gnum4-arm64 = gnum4Arm64Build;
    pkgconf-arm64 = pkgconfArm64Build;
    bison-arm64 = bisonArm64Build;
    flex-arm64 = flexArm64Build;
    xxd-arm64 = xxdArm64Build;
    nano-arm64 = nanoArm64Build;
    libffi-arm64 = libffiArm64Build;
    expat-arm64 = expatArm64Build;
    pcre2-arm64 = pcre2Arm64Build;
    libev-arm64 = libevArm64Build;
    libpng-arm64 = libpngArm64Build;
    freetype2-arm64 = freetype2Arm64Build;
    fontconfig-arm64 = fontconfigArm64Build;
    libxml2-arm64 = libxml2Arm64Build;
    yajl-arm64 = yajlArm64Build;
    glib-arm64 = glibArm64Build;
    userland = userlandBuild;
    userland-arm64 = userlandArm64Build;
    coreFoundation-arm64 = coreFoundationArm64Build;
    i3statusShim-arm64 = i3statusShimArm64Build;
    icuCore-arm64 = icuCoreArm64Build;
    iokit = iokitBuild;
    iokit-arm64 = iokitArm64Build;
    libcxxDylib-arm64 = libcxxDylibArm64Build;
    libcxxabiDylib-arm64 = libcxxabiDylibArm64Build;
    libobjc-arm64 = libobjcArm64Build;
    pdVirglShim-arm64 = pdVirglShimArm64Build;
    xkeyboardConfig-arm64 = xkeyboardConfigArm64Build;
    xlibLocale-arm64 = xlibLocaleArm64Build;
    xvfbFonts-arm64 = xvfbFontsArm64Build;
    atspi2Core-arm64 = atspi2CoreArm64Build;
    autoconf-arm64 = autoconfArm64Build;
    automake-arm64 = automakeArm64Build;
    cairo-arm64 = cairoArm64Build;
    cairoGobject-arm64 = cairoGobjectArm64Build;
    curl-arm64 = curlArm64Build;
    dbus-arm64 = dbusArm64Build;
    dillo-arm64 = dilloArm64Build;
    dmenu-arm64 = dmenuArm64Build;
    fastfetch-arm64 = fastfetchArm64Build;
    fastfetch-arm64-nogl = fastfetchNoGLArm64Build;
    vmprobe-arm64 = vmprobeArm64Build;
    fltk-arm64 = fltkArm64Build;
    foundation-arm64 = foundationArm64Build;
    swift-runtime = swiftRuntimeBuild;
    swift-toolchain = swiftToolchain;
    swift-runtime-arm64 = swiftRuntimeArm64Build;
    framework-compat-arm64 = frameworkCompatArm64Build;
    fribidi-arm64 = fribidiArm64Build;
    gdkPixbuf-arm64 = gdkPixbufArm64Build;
    git-arm64 = gitArm64Build;
    gtk3-arm64 = gtk3Arm64Build;
    gtk3-nox = gtk3NoxBuild;
    shared-mime-info = sharedMimeInfoBuild;
    minibrowser-app = minibrowserAppBuild;
    web = webAppBuild;
    harfbuzz-arm64 = harfbuzzArm64Build;
    i3-arm64 = i3Arm64Build;
    ioreg-arm64 = ioregArm64Build;
    libXft-arm64 = libXftArm64Build;
    libcurlDylib-arm64 = libcurlDylibArm64Build;
    libcxxTest-arm64 = libcxxTestArm64Build;
    libepoxy-arm64 = libepoxyArm64Build;
    libfontenc-arm64 = libfontencArm64Build;
    libutf8proc-arm64 = libutf8procArm64Build;
    libzDylib-arm64 = libzDylibArm64Build;
    mesa-arm64 = mesaArm64Build;
    mesaDemos-arm64 = mesaDemosArm64Build;
    migcomDarwin-arm64 = migcomDarwinArm64Build;
    openglFramework-arm64 = openglFrameworkArm64Build;
    openssh-arm64 = opensshArm64Build;
    pango-arm64 = pangoArm64Build;
    python-arm64 = pythonArm64Build;
    security-arm64 = securityArm64Build;
    systemConfiguration-arm64 = systemConfigurationArm64Build;
    diskArbitration = diskArbitrationBuild;
    symptomReporter = symptomReporterBuild;
    protocolBuffer = protocolBufferBuild;
    wirelessDiagnostics = wirelessDiagnosticsBuild;
    iokitcf-static = iokitCFStaticBuild;
    iomediacheck = iomediacheckBuild;
    startupNotification-arm64 = startupNotificationArm64Build;
    xcalc-arm64 = xcalcArm64Build;
    xcb-arm64 = xcbArm64Build;
    xcbCursor-arm64 = xcbCursorArm64Build;
    xcbImage-arm64 = xcbImageArm64Build;
    xcbKeysyms-arm64 = xcbKeysymsArm64Build;
    xcbRenderUtil-arm64 = xcbRenderUtilArm64Build;
    xcbUtil-arm64 = xcbUtilArm64Build;
    xcbWm-arm64 = xcbWmArm64Build;
    xcbXrm-arm64 = xcbXrmArm64Build;
    xclock-arm64 = xclockArm64Build;
    xeyes-arm64 = xeyesArm64Build;
    xkbcommon-arm64 = xkbcommonArm64Build;
    xkbcomp-arm64 = xkbcompArm64Build;
    xlib-arm64 = xlibArm64Build;
    xmessage-arm64 = xmessageArm64Build;
    xorg-arm64 = xorgArm64Build;
    xterm-arm64 = xtermArm64Build;
    xvfb-arm64 = xvfbArm64Build;
    xvfbLibICE-arm64 = xvfbLibICEArm64Build;
    xvfbLibSM-arm64 = xvfbLibSMArm64Build;
    xvfbLibXau-arm64 = xvfbLibXauArm64Build;
    xvfbLibXaw-arm64 = xvfbLibXawArm64Build;
    xvfbLibXcursor-arm64 = xvfbLibXcursorArm64Build;
    xvfbLibXdmcp-arm64 = xvfbLibXdmcpArm64Build;
    xvfbLibXext-arm64 = xvfbLibXextArm64Build;
    xvfbLibXfixes-arm64 = xvfbLibXfixesArm64Build;
    xvfbLibXfont2-arm64 = xvfbLibXfont2Arm64Build;
    xvfbLibXi-arm64 = xvfbLibXiArm64Build;
    xvfbLibXkbfile-arm64 = xvfbLibXkbfileArm64Build;
    xvfbLibXmu-arm64 = xvfbLibXmuArm64Build;
    xvfbLibXpm-arm64 = xvfbLibXpmArm64Build;
    xvfbLibXrandr-arm64 = xvfbLibXrandrArm64Build;
    xvfbLibXrender-arm64 = xvfbLibXrenderArm64Build;
    xvfbLibXt-arm64 = xvfbLibXtArm64Build;
    xvfbLibxcvt-arm64 = xvfbLibxcvtArm64Build;
    xvfbPixman-arm64 = xvfbPixmanArm64Build;
  }
    # Ladybird for one board's cores: pd.arm64.ladybird-<board> and pd.arm64.ladybird-app-<board>
    // lib.mapAttrs' (board: p: lib.nameValuePair "ladybird-${board}-arm64" p) arm64.ladybirdArm64Boards
    // lib.mapAttrs' (board: p: lib.nameValuePair "ladybird-app-${board}-arm64" p) arm64.ladybirdAppArm64Boards;

in
{ inherit arm64Packages commonPackages fullBuild imageContents imageExtraPackageSet linuxApps linuxPackages
    probePackages riscv64 splitBaseSystem splitBaseSystemMinimal splitBaseSystemStripped; }
