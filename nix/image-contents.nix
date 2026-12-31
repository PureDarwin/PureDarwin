# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# What actually goes into an image: the base system splits, the extra guest
# package set layered on top, and the host-side (Linux) tooling used to build
# and run them.
{
# the x86_64 PureDarwin package set (nix/pd/scope.nix)
  pd
, darwinCrossToolchain
, exoBuild
, fastfetchNoGLArm64Build
, vmprobeArm64Build
, panfrostprobeArm64Build ? null
, sun50iGlRootArm64Bundle ? null
, sun50iDhcpArm64Bundle ? null
, foundationArm64Build
, utilityAppBuilds ? [ ]
, iosurfaceTestsBuild ? null
, garconBuild
, imageExtraPackagesArm64
, imageExtraPackagesArm64Nox
, imageExtraPackagesArm64Sc8280xp ? [ ]
, imageExtraPackagesArm64VirtFull ? [ ]
, imageExtraPackagesArm64Configd
, sudoArm64Build ? null
, elftransArm64Build ? null
, pdpolyglotA64Build ? null
, elftransX86Arm64Build ? null
, iographicsBuild
, llvmCrossBuild
, mesaVenusWaylandBuild
, isDarwin
, kc-tools
, kernelArm64Build
, kernelArm64VirtBuild
, kernelArm64VirtDebugBuild
, kernelArm64VirtAmpBuild
, kernelArm64T8010Build
, kernelArm64T8010DebugBuild
, kernelArm64S8000Build
, kernelArm64S8000DebugBuild
, kernelArm64T8103Build
, kernelArm64T8103DebugBuild
, kernelArm64Bcm2837Build
, kernelArm64Bcm2837DebugBuild
, kernelArm64Sun50iBuild
, kernelArm64Sun50iDebugBuild
, kernelArm64Sc8280xpBuild
, kernelArm64Sc8280xpDebugBuild
, kernelArm64Sdm670Build
, kernelArm64X1e80100DebugBuild
, kernelArm64Virt4kDebugBuild
, compilerRtArmv6Build
, kernelBuild
, kernelDebugBuild
, kernelDsymBuild
, kernelSource
, kextsArm64Build
, drmMsmArm64Build ? null
, drmPanfrostArm64Build ? null
, drmNouveauArm64Build ? null
, nouveauFirmwareGm20b ? null
, tegra210XusbFirmware ? null
, tegra210Dtb ? null
# the ThinkPad X13s's device tree, installed on the esp of its image
, x13sDtb ? null
, tx1GlRootArm64Bundle ? null
, tx1DesktopArm64Bundle ? null
, a690GlArm64Bundle ? null
, a690VkArm64Bundle ? null
, vulkanCtsArm64Build ? null
, a690CtsArm64Bundle ? null
, argonMsmArm64Bundle ? null
, argonDesktopMsmArm64Bundle
, argonDesktopSc8280xpArm64Packages ? [ ]
# board: packages: the packages with Ladybird.app built for the board's cores (nix/arm64.nix)
, withBoardLadybirdArm64 ? (_: packages: packages)
, kextsBuild
, lib
, nixPortPackages
, libiconvArm64Build
, libxfce4uiBuild
, libxfce4utilBuild
, libxfce4windowingBuild
, migcomDarwinBuild
, mkPureDarwinBuild
, clangCrossBuild
, dsymutilBuild
, kcToolsGuestBuild
, nativeLd
, pkgs
, splitBaseSystemArm64VirtMinimal
, splitBaseSystemArm64VirtMinimalRelease
, splitBaseSystemArm64Sc8280xp
, splitBaseSystemArm64VirtWayland
, splitBaseSystemArm64VirtUserland
, system
, toyboxArm64Build
, thunarBuild
, xfce4AppfinderBuild
, xfce4PanelBuild
, xfce4SessionBuild
, xfce4SettingsBuild
, xfce4TerminalBuild
, xfconfBuild
, xfdesktopBuild
, xfwm4Build
, xnu-loader
, xnuHeadersBuild
, xnuHeadersArm64Build
, xxdBuild
, asmjitTestArm64Build
, pdpolyglotArm64Build ? null
# the arm64 PureDarwin package set, for native builds to compare translated ones with
, pdArm64 ? null
, zshArm64Build
, pdadbdArm64Build ? null
# the drm drivers (amdgpu, i915) in the aux KC by default with their firmware, the GOP
# framebuffer stays the fallback when none attaches
, kcGpuBuild
, gpuDefaultPackages
, mesaDefaultBuild
# the dyld shared cache builder for the build host, for the images that ship a shared cache
, pdCacheBuilder ? null
}:

let
  # the whole-tree filter runs per path, so primops only, lib.hasPrefix and lib.removePrefix go through warnIf
  repoRoot = "${toString ../.}/";
  repoRootLen = builtins.stringLength repoRoot;
  # the kernel, libSystem and the userland: Apple's releases under the APSL, BSD code, PureDarwin's own
  baseSystemLicences = with lib.licenses; [ apsl20 bsd2 bsd3 mpl20 mit ];
  fullBuild = mkPureDarwinBuild {
    pname = "puredarwin";
    # the whole tree for the one-shot CMake build, without the Nix files it never reads, so editing them doesn't
    # change this build
    src = lib.cleanSourceWith {
      src = ../.;
      filter = path: type:
        let
          p = toString path;
          rel = if builtins.substring 0 repoRootLen p == repoRoot then builtins.substring repoRootLen (builtins.stringLength p) p else p;
        in
        !(rel == "flake.nix" || rel == "flake.lock" || rel == "nix" || builtins.substring 0 4 rel == "nix/");
    };
    buildTargets = [ "xnu" "kexts" "libsystem_kernel" ];
    installUserland = false;
    installKernel = false;
    installBaseSystem = true;
    enableIOGraphicsFamily = true;
  };
  splitBaseSystem = pkgs.runCommand "puredarwin-basesystem-split-0.1" { meta.license = baseSystemLicences; } (''
    mkdir -p "$out"
    cp -a ${kernelBuild}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${kextsBuild}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.libSystem}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.userland}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.tcc}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.bluetooth}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.cctools}/. "$out/"
  '' + lib.optionalString (pd.launchd != null) ''
    chmod -R u+w "$out"
    cp -a ${pd.launchd}/. "$out/"
    chmod -R u+w "$out"
  '' + lib.optionalString (pd.launchctl != null) ''
    cp -a ${pd.launchctl}/. "$out/"
    chmod -R u+w "$out"
    if [ -e "$out/pd-sbin/launchd" ]; then
      mkdir -p "$out/sbin"
      cp "$out/pd-sbin/launchd" "$out/sbin/launchd"
      rm -rf "$out/pd-sbin"
    fi
  ''
  + ''
    chmod -R u+w "$out"
    cp -a ${pd.bmake}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xvfb}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xeyes}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xkbcomp}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xkeyboardConfig}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xvfbFonts}/. "$out/"
  '');
  # splitBaseSystem bakes Xvfb/xeyes/xkbcomp straight into the base, so the
  # Wayland-only image needs its own split. xkeyboard-config stays: libxkbcommon
  # reads that data directly and never shells out to xkbcomp.
  mkSplitBaseSystemWayland = { name, withKernel, withCctools ? true }: pkgs.runCommand name { meta.license = baseSystemLicences; } (''
    mkdir -p "$out"
    ${lib.optionalString withKernel "cp -a ${kernelBuild}/. \"$out/\"\nchmod -R u+w \"$out\"\ncp -a ${kextsBuild}/. \"$out/\"\nchmod -R u+w \"$out\"\n"}cp -a ${pd.libSystem}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.userlandNox}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.tcc}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.bluetooth}/. "$out/"
    chmod -R u+w "$out"
  '' + lib.optionalString withCctools ''
    cp -a ${pd.cctools}/. "$out/"
    chmod -R u+w "$out"
  '' + lib.optionalString (pd.launchd != null) ''
    chmod -R u+w "$out"
    cp -a ${pd.launchd}/. "$out/"
    chmod -R u+w "$out"
  '' + lib.optionalString (pd.launchctl != null) ''
    cp -a ${pd.launchctl}/. "$out/"
    chmod -R u+w "$out"
    if [ -e "$out/pd-sbin/launchd" ]; then
      mkdir -p "$out/sbin"
      cp "$out/pd-sbin/launchd" "$out/sbin/launchd"
      rm -rf "$out/pd-sbin"
    fi
  '' + ''
    chmod -R u+w "$out"
    cp -a ${pd.bmake}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xkeyboardConfig}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.xvfbFonts}/. "$out/"
    chmod -R u+w "$out"
    # startx builds as part of the userland, but there is no X server here.
    rm -f "$out/bin/startx" "$out/usr/bin/startx"
  '');
  splitBaseSystemWayland = mkSplitBaseSystemWayland { name = "puredarwin-basesystem-split-wayland-0.1"; withKernel = true; };
  # the same base without the kernel and kexts, for pdlinux
  splitBaseSystemWaylandUserland = mkSplitBaseSystemWayland { name = "puredarwin-basesystem-split-wayland-userland-0.1"; withKernel = false; withCctools = false; };
  splitBaseSystemStripped = pkgs.runCommand "puredarwin-basesystem-split-0.1" { meta.license = baseSystemLicences; } (''
    mkdir -p "$out"
    cp -a ${kernelBuild}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${kextsBuild}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.libSystem}/. "$out/"
  '' + lib.optionalString (pd.launchd != null) ''
    chmod -R u+w "$out"
    cp -a ${pd.launchd}/. "$out/"
    chmod -R u+w "$out"
  '' + lib.optionalString (pd.launchctl != null) ''
    cp -a ${pd.launchctl}/. "$out/"
    chmod -R u+w "$out"
    if [ -e "$out/pd-sbin/launchd" ]; then
      mkdir -p "$out/sbin"
      cp "$out/pd-sbin/launchd" "$out/sbin/launchd"
      rm -rf "$out/pd-sbin"
    fi
  '');
  splitBaseSystemStrippedDebug = pkgs.runCommand "puredarwin-basesystem-split-0.1" { meta.license = baseSystemLicences; } (''
    mkdir -p "$out"
    cp -a ${kernelDebugBuild}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${kextsBuild}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.libSystem}/. "$out/"
  '' + lib.optionalString (pd.launchd != null) ''
    chmod -R u+w "$out"
    cp -a ${pd.launchd}/. "$out/"
    chmod -R u+w "$out"
  '' + lib.optionalString (pd.launchctl != null) ''
    cp -a ${pd.launchctl}/. "$out/"
    chmod -R u+w "$out"
    if [ -e "$out/pd-sbin/launchd" ]; then
      mkdir -p "$out/sbin"
      cp "$out/pd-sbin/launchd" "$out/sbin/launchd"
      rm -rf "$out/pd-sbin"
    fi
  '');

  # Stripped base plus the CLI userland (sw_vers, mount, virgl-smoke,
  # etc.) - a lean image that still has usable tools, without the heavy
  # tcc/cctools/X of the full base.
  # Stripped base plus the CLI userland (sw_vers, mount, virgl-smoke,
  # etc.) - a lean image that still has usable tools, without the heavy
  # tcc/cctools/X of the full base.
  splitBaseSystemMinimal = pkgs.runCommand "puredarwin-basesystem-split-0.1" { meta.license = baseSystemLicences; } ''
    mkdir -p "$out"
    cp -a ${splitBaseSystemStripped}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.userland}/. "$out/"
  '';


  splitBaseSystemMinimalDebug = pkgs.runCommand "puredarwin-basesystem-split-0.1" { meta.license = baseSystemLicences; } ''
    mkdir -p "$out"
    cp -a ${splitBaseSystemStrippedDebug}/. "$out/"
    chmod -R u+w "$out"
    cp -a ${pd.userland}/. "$out/"
  '';

  imageExtraPackageSet = {
    # Multi-user Nix; image.nix adds its build users when this is present.
    nix = nixPortPackages.nix;
    wine = pd.wine;
    # winetricks and the cabextract it unpacks Microsoft's redistributables with (corefonts and the like)
    cabextract = pd.cabextract;
    winetricks = pd.winetricks;
    # Direct3D over Vulkan for Wine prefixes, set up with pd-dxvk
    dxvk = pd.dxvk;
    libX11-shared = pd.libX11SharedBuild;
    libxcb-shared = pd.libxcbSharedBuild;
    libXau-shared = pd.libXauSharedBuild;
    libXdmcp-shared = pd.libXdmcpSharedBuild;
    libXext-shared = pd.libXextSharedBuild;
    libXrender-shared = pd.libXrenderSharedBuild;
    libXfixes-shared = pd.libXfixesSharedBuild;
    libXi-shared = pd.libXiSharedBuild;
    libXcursor-shared = pd.libXcursorSharedBuild;
    libXrandr-shared = pd.libXrandrSharedBuild;
    libXxf86vm-shared = pd.libXxf86vm;
    nettle = pd."nettle-shared";
    gnutls = pd.gnutls;
    glib-networking = pd."glib-networking";
    # llvmpipe and lavapipe JIT through libLLVMDrivers at runtime, the compilers use libLLVM
    llvm = llvmCrossBuild;
    llvm-drivers = pd.llvmDrivers;
    vulkan-loader = pd.vulkanLoader;
    vulkan-tools = pd."vulkan-tools";
    libxshmfence = pd.libxshmfence;
    xvfb = pd.xvfb;
    xorg = pd.xorg;
    xwayland = pd.xwayland;
    wayland = pd.wayland;
    wlroots = pd.wlroots;
    sway = pd.sway;
    # sway links libjson-c as a dylib, so it has to be on the image and not
    # only in the build closure.
    json-c = pd.jsonc;
    libdrm = pd.libdrm;
    pdsurface = pd.pdsurface;
    libgbm = pd.libgbm;
    libxcvt = pd.libxcvt;
    xeyes = pd.xeyes;
    xclock = pd.xclock;
    xcalc = pd.xcalc;
    xmessage = pd.xmessage;
    dillo = pd.dillo;
    libz-dylib = pd.libzDylib;
    libxar-dylib = pd.libxarDylib;
    xar = pd.xarTool;
    libedit-dylib = pd.libeditDylib;
    libbz2-dylib = pd.libbz2Dylib;
    libncurses-dylib = pd.libncursesDylib;
    libxcselect = pd.libxcselect;
    clt-sdk = pd.cltSdk;
    libpanel-dylib = pd.libpanelDylib;
    libform-dylib = pd.libformDylib;
    libutil-dylib = pd.libutilDylib;
    liblzma-dylib = pd.liblzmaDylib;
    libxml2-dylib = pd.libxml2Dylib;
    libxslt-dylib = pd.libxsltDylib;
    libpcap-dylib = pd.libpcapDylib;
    kerberos = pd.kerberos;
    opencl = pd.opencl;
    libexslt-dylib = pd.libexsltDylib;
    libpcre-dylib = pd.libpcreDylib;
    libcrypto-dylib = pd.libcryptoDylib;
    libssl-dylib = pd.libsslDylib;
    libffi-dylib = pd.libffiDylib;
    libsqlite3-dylib = pd.libsqlite3Dylib;
    libexpat-dylib = pd.libexpatDylib;
    libapr-dylib = pd.libaprDylib;
    libaprutil-dylib = pd.libaprutilDylib;
    libcurl-dylib = pd.libcurl;
    dbus = pd.dbus;
    libxml2 = pd.libxml2;
    at-spi2-core = pd.atspi2Core;
    libepoxy = pd.libepoxy;
    gdk-pixbuf = pd.gdkPixbuf;
    cairo-gobject = pd.cairoGobject;
    libXrandr = pd.libXrandr;
    gtk3 = pd.gtk3;
    gtk-layer-shell = pd.gtkLayerShell;
    libpng = pd.libpng;
    libcroco = pd.libcroco;
    librsvg = pd.librsvg;
    gettext = pd.gettext;
    #webkitgtk = webkitgtkBuild;
    libsoup = pd.libsoup;
    sqlite = pd.sqlite;
    libpsl = pd.libpsl;
    nghttp2 = pd.nghttp2;
    libgcrypt = pd.libgcrypt;
    libgpg-error = pd."libgpg-error";
    libtasn1 = pd.libtasn1;
    libjpeg = pd.libjpeg;
    libwebp = pd.libwebp;
    libutf8proc = pd.libutf8proc;
    xxd = xxdBuild;
    xz = pd.xz;
    unzip = pd.unzip;
    zip = pd.zip;
    bc = pd.bc;
    mandoc = pd.mandoc;
    tcpdump = pd.tcpdump;
    # hdiutil, installer, pkgutil, open and the apps behind disk images, packages and archives
    appinstall = pd.appinstall;
    bzip2 = pd.bzip2;
    xterm = pd.xterm;
    xkbcomp = pd.xkbcomp;
    xkeyboard-config = pd.xkeyboardConfig;
    libx11-locale = pd.xlibLocale;
    fonts = pd.xvfbFonts;
    libiconv = pd.libiconv;
    nano = pd.nano;
    less = pd.less;
    vim = pd.vim;
    htop = pd.htop;
    stty = pd.stty;
    # /usr/bin/rsync
    openrsync = pd.openrsync;
    mtree = pd.mtree;
    gzip = pd.gzip;
    patch = pd.patch;
    bmake = pd.bmake;
    gnumake = pd.gnumake;
    ninja = pd.ninja;
    cmake = pd.cmake;
    clang = clangCrossBuild;
    dsymutil = dsymutilBuild;
    kc-tools-guest = kcToolsGuestBuild;
    meson = pd.meson;
    pkgconf = pd.pkgconf;
    gnum4 = pd.gnum4;
    autoconf = pd.autoconf;
    automake = pd.automake;
    bison = pd.bison;
    flex = pd.flex;
    python = pd.python;
    perl = pd.perl;
    zsh = pd.zsh;
    # /bin/bash: Darwin software and Nix's sandbox profiles expect it.
    bash = pd.bash;
    toybox = pd.toybox.override { withTarWrapper = false; };
    # bsdtar is /usr/bin/tar as on macOS, MacPorts and pkg tools pass it bsdtar switches
    bsdtar = pd.bsdtar;
    file = pd.file;
    openssl = pd.openssl;
    curl = pd.curl;
    wget = pd.wget;
    openssh = pd.openssh;
    git = pd.git;
    migcomDarwin = migcomDarwinBuild;
    ioreg = pd.ioreg;
    pmset = pd.pmset;
    nproc = pd.nproc;
    top = pd.top;
    # plutil and defaults, PureDarwin's own on CoreFoundation
    plutil = pd.plutil;
    defaults = pd.defaults;
    # PlistBuddy, scutil --get and caffeinate
    plisttools = pd.plisttools;
    dtrace = pd.dtrace;
    xkbcommon = pd.xkbcommon;
    fastfetch = pd.fastfetch;
    # on-device test runner, /usr/bin/pd-selftest
    pd-selftest = pd."pd-selftest";
    # the AppKit tests pd-selftest runs on the desktop, /usr/libexec/pd-selftest
    nsalert-test = pd."nsalert-test";
    corefoundation = pd.corefoundation;
    onyx2d = pd.onyx2d;
    coregraphics = pd.coregraphics;
    coretext = pd.coretext;
    # AppKit links both, without them no AppKit app loads
    quartzcore = pd.quartzcore;
    corevideo = pd.corevideo;
    coredata = pd.coredata;
    cg-screen-demo = pd."cg-screen-demo";
    pdres = pd.pdres;
    # displaymode: modes with refresh rates, a saved mode per display, CVT modes, EDID overrides
    displaymode = pd.displaymode;
    brightness = pd.brightness;
    acpitables = pd.acpitables;
    system-fonts = pd.systemFonts;
    shared-mime-info = pd."shared-mime-info";
    icucore = pd.icu;
    libcxxabi-dylib = pd.libcxxabiDylib;
    libcxx-dylib = pd.libcxxDylib;
    libcxx-test = pd.libcxxTest;
    mesa = pd.mesaBuild;
    glu = pd.gluBuild;
    mesa-demos = pd.mesaDemos;
    pd-virgl-shim = pd.pdVirglShim;
    libobjc = pd.libobjc;
    foundation = pd.foundation;
    framework-compat = pd."framework-compat";
    swift-runtime = pd.swiftRuntime;
    # libswiftFoundation, which framework-compat re-exports from Foundation, and what it links
    swift-supplemental = pd.swiftSupplemental;
    swift-foundation = pd.swiftFoundation;
    swift-foundation-overlay = pd.swiftFoundationOverlay;
    # libswiftCoreGraphics and libswiftAppKit, which Swift apps link
    # elftrans, which runs Linux x86_64 ELF programs
    elftrans = pd.elftrans;
    swift-frameworks = pd.swiftFrameworks;
    # SwiftUI and AppIntents, which the minimal images already carry and SwiftUI apps link
    swiftui = pd.swiftui;
    # Charts, Swift Charts over SwiftUI, which iTerm2 links
    charts = pd.charts;
    appintents = pd.appintents;
    # CryptoKit.framework, the hash functions the Xcode toolchain links
    cryptokit = pd.cryptokit;
    # libswiftSystem, FilePath and the like, which plutil links
    swift-system = pd.swiftSystem;
    tzdata = pd.tzdata;
    tcl = pd.tcl;
    cocoa = pd.cocoa;
    app-frameworks = pd.appFrameworks;
    javascriptcore = pd.javascriptcore;
    audiotoolbox = pd.audiotoolbox;
    # the General MIDI bank the DLS synth plays, about 148 MB
    fluid-soundfont = pd.fluidSoundfont;
    pcmplay = pd.pcmplay;
    coreaudiod = pd.coreaudiod;
    crashreporterd = pd.crashreporterd;
    carbon = pd.carbon;
    iosurface = pd.iosurface;
    iokit = pd.iokit;
    coreServices = pd.coreservices;
    security = pd.security;
    certificates-bundle = pd."certificates-bundle";
    symptomReporter = pd.symptomReporter;
    systemConfiguration = pd.systemConfiguration;
    diskArbitration = pd.diskArbitration;
    iomediacheck = pd.iomediacheck;
    opengl-framework = pd.openglFrameworkBuild;
    i3 = pd.i3;
    i3status = pd.i3statusShim;
    startup-notification = pd."startup-notification";
    libX11 = pd.libX11;
    libxcb = pd.libxcb;
    libxcb-util = pd."libxcb-util";
    libxcb-keysyms = pd."libxcb-keysyms";
    libxcb-wm = pd.xcbWm;
    libxcb-render-util = pd."libxcb-render-util";
    libxcb-image = pd."libxcb-image";
    libxcb-cursor = pd.libxcbcursor;
    xcb-util-xrm = pd."xcb-util-xrm";
    libev = pd.libev;
    pcre2 = pd.pcre2;
    yajl = pd.yajl;
    cairo = pd.cairo;
    libffi = pd.libffi;
    glib = pd.glib;
    fribidi = pd.fribidi;
    harfbuzz = pd.harfbuzz;
    expat = pd.expat;
    fontconfig = pd.fontconfig;
    freetype2 = pd.freetype2;
    pango = pd.pango;
    libXft = pd.libXft;
    dmenu = pd.dmenu;
    zlib = pd.zlib;
    libXau = pd.libXau;
    libXdmcp = pd.libXdmcp;
    libXext = pd.libXext;
    libXrender = pd.libXrender;
    libXfixes = pd.libXfixes;
    libXcursor = pd.libXcursor;
    libICE = pd.libICE;
    libSM = pd.libSM;
    libXinerama = pd.xvfbLibXinerama;
    libXres = pd.libXres;
    libXcomposite = pd.libXcomposite;
    libXdamage = pd.libXdamage;
    libXpresent = pd.xvfbLibXpresent;
    libxfce4util = libxfce4utilBuild;
    xfconf = xfconfBuild;
    libwnck = pd.libwnck;
    libxfce4ui = libxfce4uiBuild;
    xfwm4 = xfwm4Build;
    libdisplay-info = pd.libdisplayInfo;
    libxfce4windowing = libxfce4windowingBuild;
    garcon = garconBuild;
    exo = exoBuild;
    xfce4-session = xfce4SessionBuild;
    xfce4-panel = xfce4PanelBuild;
    xfdesktop = xfdesktopBuild;
    xfce4-appfinder = xfce4AppfinderBuild;
    thunar = thunarBuild;
    cursor-theme = pd.cursorTheme;
    icon-themes = pd.iconThemes;
    xfce4-settings = xfce4SettingsBuild;
    vte = pd.vte;
    xfce4-terminal = xfce4TerminalBuild;
    iceauth = pd.iceauth;
    xrdb = pd.xrdb;
    xrandr = pd.xrandr;
    xinit = pd.xinit;
  };

  commonPackages = {
    darwin-toolchain = darwinCrossToolchain;
    launchd = pd.launchd;
    launchctl = pd.launchctl;
    librosetta = pd.librosetta;
    libmobilegestalt = pd.libmobilegestalt;
    applesysteminfo = pd.applesysteminfo;
    mobileasset = pd.mobileasset;
    mobiledevice = pd.mobiledevice;
    corefoundation = pd.corefoundation;
    icucore = pd.icu;
    iokit = pd.iokit;
    libobjc = pd.libobjc;
    libcxx-dylib = pd.libcxxDylib;
    libcxxabi-dylib = pd.libcxxabiDylib;
    userland = pd.userland;
    userland-nox = pd.userlandNox;
    tcc = pd.tcc;
    bluetooth = pd.bluetooth;
    cctools = pd.cctools;
    libsystem = pd.libSystem;
    libSystem = pd.libSystem;
    libapfsrw = pd.libapfsrw;
    xnu-headers = xnuHeadersBuild;
    xnu-headers-arm64 = xnuHeadersArm64Build;
    xnu = kernelBuild;
    xnu-debug = kernelDebugBuild;
    kernel = kernelBuild;
    kernel-debug = kernelDebugBuild;
    kernel-dsym = kernelDsymBuild;
    kernel-arm64 = kernelArm64Build;
    kernel-arm64-virt = kernelArm64VirtBuild;
    kernel-arm64-virt-debug = kernelArm64VirtDebugBuild;
    kernel-arm64-t8010 = kernelArm64T8010Build;
    kernel-arm64-s8000 = kernelArm64S8000Build;
    kernel-arm64-s8000-debug = kernelArm64S8000DebugBuild;
    kernel-arm64-t8103 = kernelArm64T8103Build;
    kernel-arm64-t8103-debug = kernelArm64T8103DebugBuild;
    kernel-arm64-t8010-debug = kernelArm64T8010DebugBuild;
    kernel-arm64-bcm2837 = kernelArm64Bcm2837Build;
    kernel-arm64-bcm2837-debug = kernelArm64Bcm2837DebugBuild;
    kernel-arm64-sun50i = kernelArm64Sun50iBuild;
    kernel-arm64-sun50i-debug = kernelArm64Sun50iDebugBuild;
    kernel-arm64-sc8280xp = kernelArm64Sc8280xpBuild;
    kernel-arm64-sc8280xp-debug = kernelArm64Sc8280xpDebugBuild;
    kernel-arm64-virt4k-debug = kernelArm64Virt4kDebugBuild;
    kernel-arm64-virtamp = kernelArm64VirtAmpBuild;
    compiler-rt-armv6 = compilerRtArmv6Build;
    kexts = kextsBuild;
    kexts-arm64 = kextsArm64Build;
    iographics = iographicsBuild;
    basesystem = fullBuild;
    basesystem-split = splitBaseSystem;
    default = fullBuild;
  } // imageExtraPackageSet // {
    # The Wayland stack is built only on Linux hosts; on Darwin these
    # evaluate to something that is not a derivation.
    wayland = pd.wayland;
    wayland-protocols = pd.waylandProtocols;
    neuwld = pd.neuwld;
    neuswc = pd.neuswc;
    wlroots = pd.wlroots;
    sway = pd.sway;
    xwayland = pd.xwayland;
    libX11 = pd.libX11;
    libxcb = pd.libxcb;
    freetype2 = pd.freetype2;
    ncurses = pd.ncurses;
    libiconv = pd.libiconv;
    libxkbfile = pd.libxkbfile;
    libxcb-util = pd."libxcb-util";
    libxcb-keysyms = pd."libxcb-keysyms";
    libxcb-wm = pd.xcbWm;
    libxcb-render-util = pd."libxcb-render-util";
    libxcb-image = pd."libxcb-image";
    libxcb-cursor = pd.libxcbcursor;
    xcb-util-xrm = pd."xcb-util-xrm";
    libev = pd.libev;
    pcre2 = pd.pcre2;
    yajl = pd.yajl;
    startup-notification = pd."startup-notification";
    xfconf = xfconfBuild;
    libxfce4util = libxfce4utilBuild;
    libxfce4ui = libxfce4uiBuild;
    libxfce4windowing = libxfce4windowingBuild;
    libwnck = pd.libwnck;
    garcon = garconBuild;
    exo = exoBuild;
    xfwm4 = xfwm4Build;
    xfce4-session = xfce4SessionBuild;
    xfce4-panel = xfce4PanelBuild;
    xfdesktop = xfdesktopBuild;
    xfce4-appfinder = xfce4AppfinderBuild;
    thunar = thunarBuild;
    xfce4-settings = xfce4SettingsBuild;
    vte = pd.vte;
    xfce4-terminal = xfce4TerminalBuild;
    cairo = pd.cairo;
    libffi = pd.libffi;
    glib = pd.glib;
    fribidi = pd.fribidi;
    harfbuzz = pd.harfbuzz;
    expat = pd.expat;
    fontconfig = pd.fontconfig;
    pango = pd.pango;
    i3 = pd.i3;
    i3status = pd.i3statusShim;
    openssh = pd.openssh;
    gnumake = pd.gnumake;
    ninja = pd.ninja;
    cmake = pd.cmake;
    clang = clangCrossBuild;
    kc-tools-guest = kcToolsGuestBuild;
    meson = pd.meson;
    pkgconf = pd.pkgconf;
    gnum4 = pd.gnum4;
    autoconf = pd.autoconf;
    automake = pd.automake;
    bison = pd.bison;
    flex = pd.flex;
    python = pd.python;
    perl = pd.perl;
  };

  linuxPackages =
    let
      # the x86-only boot programs (BIOS stage, 32-bit UEFI) come from the x86_64-linux set on any other
      # host: nixpkgs has i686 and BIOS packages only on x86, and they are small enough for any x86 builder
      x86System = if pkgs.stdenv.buildPlatform.isx86 then system else "x86_64-linux";
      x86Pkgs = if pkgs.stdenv.buildPlatform.isx86 then pkgs else import pkgs.path { system = x86System; };
      makeXnuLoaderHostBuild = makeXnuLoaderBuildOn pkgs;
      makeXnuLoaderBuildOn = pkgs: loader: crossPkgs:
        let
          efiInputTarget =
            if crossPkgs.stdenv.hostPlatform.isx86_64
            then "elf64-x86-64"
            else if crossPkgs.stdenv.hostPlatform.isi686
            then "elf32-i386"
            else "elf64-littleaarch64";
        in
        (loader.override {
          stdenv = crossPkgs.stdenv;
          gnu-efi = crossPkgs.gnu-efi;
        }).overrideAttrs (old: {
          nativeBuildInputs = [
            pkgs.cmake
            pkgs.coreutils
            pkgs.dosfstools
            pkgs.mtools
          ];
          # The unwrapped binutils installs only target-prefixed tools in bin/
          # for a cross set, so bin/ld and bin/objcopy do not exist there and
          # the link fails with "No such file or directory". The wrapper does
          # carry the prefixed names.
          cmakeFlags = (old.cmakeFlags or [ ]) ++ [
            "-DCMAKE_LINKER=${crossPkgs.stdenv.cc.bintools}/bin/${crossPkgs.stdenv.cc.targetPrefix}ld"
            "-DCMAKE_OBJCOPY=${crossPkgs.stdenv.cc.bintools}/bin/${crossPkgs.stdenv.cc.targetPrefix}objcopy"
          ];
          postPatch = (old.postPatch or "") + ''
            if grep -q -- '--target=efi-app-''${ARCH}' CMakeLists.txt; then
              substituteInPlace CMakeLists.txt \
                --replace-fail 'COMMAND ''${CMAKE_OBJCOPY}' \
                  'COMMAND ''${CMAKE_OBJCOPY} --input-target=${efiInputTarget}' \
                --replace-fail '--target=efi-app-''${ARCH}' \
                  '--output-target=efi-app-''${ARCH}'
            fi
          '';
        });
      xnuLoaderDefault = makeXnuLoaderHostBuild xnu-loader.packages.${system}.default pkgs.pkgsCross.gnu64;
      xnuLoaderArm64 = makeXnuLoaderHostBuild xnu-loader.packages.${system}.arm64-virt pkgs.pkgsCross.aarch64-multiplatform;
      xnuLoaderArm64Virt4k = makeXnuLoaderHostBuild xnu-loader.packages.${system}.arm64-virt-4k pkgs.pkgsCross.aarch64-multiplatform;
      xnuLoaderArm64Sc8280xp = makeXnuLoaderHostBuild xnu-loader.packages.${system}.arm64-sc8280xp pkgs.pkgsCross.aarch64-multiplatform;
      # 32-bit UEFI on a 64-bit CPU: the firmware loads only IA32 PE images,
      # while the kernel it boots stays x86_64. Built from the i686 set so
      # libgcc, gnu-efi and binutils are all 32-bit.
      xnuLoaderIa32 = makeXnuLoaderBuildOn x86Pkgs xnu-loader.packages.${x86System}.ia32 x86Pkgs.pkgsi686Linux;
      kcBuild = pkgs.callPackage ./pkgs/toolchain/kc.nix {
        kernel = kernelBuild;
        kexts = kextsBuild;
        kcTools = kc-tools.packages.${system}.default;
      };
      kcDebugBuild = pkgs.callPackage ./pkgs/toolchain/kc.nix {
        kernel = kernelDebugBuild;
        kexts = kextsBuild;
        kcTools = kc-tools.packages.${system}.default;
      };
      # an arm64 collection from the board table: the board's recipe and kcBase, extra on top
      boardKc = board: kernel: extra: let b = (import ./boards.nix).boards.${board}; in
        pkgs.callPackage ./pkgs/toolchain/${b.kc}.nix ({
          inherit kernel;
          kexts = kextsArm64Build;
          kcTools = kc-tools.packages.${system}.default;
        } // lib.optionalAttrs (b.kc != "kc-arm64-bcm2837") { inherit kernelSource; }
          // lib.optionalAttrs (b ? kcBase) { inherit (b) kcBase; } // extra);
      kcArm64DebugBuild = boardKc "virt" kernelArm64VirtDebugBuild { };
      kcArm64ReleaseBuild = boardKc "virt" kernelArm64VirtBuild { };
      # the A733 kernel: VIRT with an E and a P cluster for the AMP (Edge) scheduler
      kcArm64A733ReleaseBuild = boardKc "virtamp" kernelArm64VirtAmpBuild { };
      # M1 for darwin-vm: the virt collection's kexts over the T8103 kernel, same large-memory base
      kcArm64T8103DebugBuild = boardKc "t8103" kernelArm64T8103DebugBuild { };
      kcArm64T8010DebugBuild = boardKc "t8010" kernelArm64T8010DebugBuild { };
      # the A9 (S8000) collection for Inferno's s8000 machine, the same kext set as T8010
      kcArm64S8000DebugBuild = (boardKc "s8000" kernelArm64S8000DebugBuild {
        # Inferno patches the apfs kext and needs it present
        extraKexts = [ "pthread" "Sandbox" "amfi" "apfs" "PDStubAppleMobileFileIntegrity" "PDStubAppleImage4" "PDStubImage4"
          "PDStubAppleFirmwareUpdateKext" "PDStubAppleS5L8960XWatchDogTimer" ];
      }).overrideAttrs { pname = "puredarwin-kc-arm64-s8000"; };
      kcArm64T8010ReleaseBuild = boardKc "t8010" kernelArm64T8010Build { };
      kcArm64Bcm2837ReleaseBuild = boardKc "bcm2837" kernelArm64Bcm2837Build { };
      kcArm64Bcm2837DebugBuild = boardKc "bcm2837" kernelArm64Bcm2837DebugBuild { };
      # 4KB-page VIRT: the collection header sits at the classic ARM64_KC_BASE
      kcArm64Virt4kDebugBuild = boardKc "virt4k" kernelArm64Virt4kDebugBuild { };
      # Same collection as VIRT4K (classic geometry, kcBase = ARM64_KC_BASE); the
      # board differs from QEMU only in the platform expert's peripherals
      # the drm layer and the mali-g31 driver ride along, the mali attaches only with pdpanfrost=1
      kcArm64Sun50iReleaseBuild = boardKc "sun50i" kernelArm64Sun50iBuild {
        extraKexts = [
          "${drmPanfrostArm64Build}/System/Library/Extensions/PDDRMDri.kext"
          "${drmPanfrostArm64Build}/System/Library/Extensions/PDDRMpanfrost.kext"
          # the emac, freebsd if_awg
          "${kextsArm64Build}/System/Library/Extensions/PDFBSDawg.kext"
        ];
        # room for the drm layer and the emac: other boards' gpus and display, the pci nic
        # and the qualcomm pin and i2c drivers
        omitKexts = [ "PDPowerVR" "PDSun60iDisplay" "PDTegraDisplay" "IOVirtIOGPU" "PDFBSDem"
          # the tegra sd and usb drivers too, the kext window ends where the kernel starts
          "PDQcomTLMM" "PDQcomGeniI2C" "PDTegraSDMMC" "PDTegraUSB" "PDTegraXUSB"
          # the h616 and h618 have no pcie, so no sata or nvme disks either
          "PDEcamPCI" "RavynAHCIPort" "IONVMEFamily" ];
      };
      # the sun50i collection plus the drm layer and the adreno driver, for the msm8916 stick
      kcArm64Msm8916Build = boardKc "sun50i" kernelArm64Sun50iBuild {
        extraKexts = [
          "${drmMsmArm64Build}/System/Library/Extensions/PDDRMDri.kext"
          "${drmMsmArm64Build}/System/Library/Extensions/PDDRMmsm.kext"
          # no display: neuswc draws into ram, pdfbd streams it out over usb
          "${kextsArm64Build}/System/Library/Extensions/PDVirtualFramebuffer.kext"
        ] ++ map (k: "${kextsArm64Build}/System/Library/Extensions/${k}.kext") [
          # the usb console and adb, the emmc, the leds, the adreno
          "PDQcomUSB" "PDQcomSDHCI" "PDUZ801LED" "PDAdreno"
          # wifi: pronto through wcnss, then wcn36xx on the 802.11 family
          "IO80211Family" "PDQcomWCNSS" "PDFBSDwcn36xx"
        ];
        # the kext window ends where the kernel starts: other boards' drivers, pci storage, the usb host,
        # virtio and the filesystems the stick never mounts make room
        omitKexts = [ "PDTegraSDMMC" "PDTegraUSB" "PDPowerVR" "PDSun60iDisplay" "PDSun50iSD" "PDTegraXUSB"
          "PDTegraDisplay" "PDQcomGeniI2C" "PDI2CHID" "PDPrecisionTouchpad" "PDEcamPCI" "RavynAHCIPort" "IONVMEFamily"
          "AppleUSBEHCI" "AppleUSBOHCI" "RavynXHCIPort" "IOVirtIOFamily" "IOVirtIOGPU" "IOVirtIOBlock" "IOVirtIONet"
          "IOGOPFramebuffer" "PDFBSDem" "PDKeyStore" "apfs" "ApfsFileSystemDriver" "hfs" "HFSEncodings" ];
      };
      # the sun50i collection plus the drm layer and nouveau, for the jetson tx1's gm20b
      kcArm64Tegra210Build = boardKc "sun50i" kernelArm64Sun50iBuild {
        extraKexts = [
          "${drmNouveauArm64Build}/System/Library/Extensions/PDDRMDri.kext"
          "${drmNouveauArm64Build}/System/Library/Extensions/PDDRMnouveau.kext"
        ];
        # nouveau needs about 6.7 MB, so drivers for other boards and unused filesystems make room
        omitKexts = [
          "hfs" "HFSEncodings" "apfs" "ApfsFileSystemDriver" "msdosfs" "IONVMEFamily" "RavynAHCIPort"
          "PDPowerVR" "PDSun60iDisplay" "PDSun50iSD"
          "IOVirtIOFamily" "IOVirtIOGPU" "IOVirtIOBlock" "IOVirtIONet"
          "PDQcomTLMM" "PDQcomGeniI2C" "PDI2CHID" "PDPrecisionTouchpad" "AppleUSBOHCI"
          # the usb host stays: PDTegraXUSB hands the xusb xhci to RavynXHCIPort for hid input
          "AppleUSBEHCI" "PDDiskImages2" "IOGOPFramebuffer" "PDEcamPCI" "PDI2CFamily"
          # the e1000 nic and FileVault have nothing on this board
          "PDFBSDem" "PDKeyStore"
        ];
      };
      kcArm64Sun50iDebugBuild = boardKc "sun50i" kernelArm64Sun50iDebugBuild { };
      kcArm64Sc8280xpReleaseBuild = boardKc "sc8280xp" kernelArm64Sc8280xpBuild {
        extraKexts = [
          "${kextsArm64Build}/System/Library/Extensions/IO80211Family.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQwx.kext"
          # the video decoder: matches and registers at boot, powers up only while a decode session needs it
          "${kextsArm64Build}/System/Library/Extensions/PDQcomIris.kext"
          "${drmMsmArm64Build}/System/Library/Extensions/PDDRMDri.kext"
          "${drmMsmArm64Build}/System/Library/Extensions/PDDRMmsm.kext"
        ];
        # with msm the kexts ran 1.5 MB past the 16 MB below the kernel: drivers for other boards,
        # qemu and usb 1/2 hosts go. the x13s keeps i2c hid, xhci, gop, nvme and the filesystems
        omitKexts = [
          "PDTegraSDMMC" "PDTegraUSB" "PDTegraXUSB" "PDTegraDisplay"
          "PDPowerVR" "PDSun60iDisplay" "PDSg2002SD" "PDSg2002Eth"
          "IOVirtIOFamily" "IOVirtIOGPU" "IOVirtIOBlock" "IOVirtIONet"
          "AppleUSBEHCI" "AppleUSBOHCI"
          # the e1000 nic is pci only, the x13s has none
          "PDFBSDem"
          # room for qwz in PDQwx: no sata and no allwinner sd slot here
          "RavynAHCIPort" "PDSun50iSD"
        ];
      };
      kcArm64Sc8280xpDebugBuild = boardKc "sc8280xp" kernelArm64Sc8280xpDebugBuild {
        extraKexts = [
          "${kextsArm64Build}/System/Library/Extensions/IO80211Family.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQwx.kext"
        ];
      };
      yogaLoader = makeXnuLoaderHostBuild xnu-loader.packages.${system}.arm64-yoga-slim7x pkgs.pkgsCross.aarch64-multiplatform;
      yogaDtb = pkgs.callPackage ./pkgs/boot/linux-dtb.nix {
        linuxSrc = pd.linux614Src;
        dts = "qcom/x1e80100-lenovo-yoga-slim7x.dts";
        # The Yoga loader publishes /arm-io/gic with one INTID cell.
        # The keyboard/touchpad controller uses SPI 373 and the touchscreen uses SPI 800.
        fixups = lib.concatMap (bus: [
          { inherit (bus) node; prop = "interrupt-parent"; type = "x"; value = "0x7ff00002"; }
          { inherit (bus) node; prop = "interrupts"; type = "u"; value = toString (32 + bus.spi); }
        ]) [
          { node = "/soc@0/geniqup@bc0000/i2c@b80000"; spi = 373; }
          { node = "/soc@0/geniqup@ac0000/i2c@a80000"; spi = 800; }
          { node = "/soc@0/pinctrl@f100000"; spi = 208; }
        ] ++ [
          { node = "/soc@0/pinctrl@f100000"; prop = "ngpios"; type = "u"; value = "239"; }
        ] ++ lib.concatMap (host: [
          # PDDesignWarePCI's iMSI: msi0-3 as GIC INTIDs, and a block below 4 GiB for the msi target
          { inherit (host) node; prop = "interrupt-parent"; type = "x"; value = "0x7ff00002"; }
          { inherit (host) node; prop = "interrupts"; type = "u"; value = host.msi; }
          { inherit (host) node; prop = "puredarwin,dma32-size"; type = "x"; value = host.dma32; }
        ]) [
          { node = "/soc@0/pci@1bf8000"; dma32 = "0x100000"; msi = [ "805" "806" "869" "870" ]; }  # pcie6a, the nvme, SPI 773 774 837 838
          # pcie4 also holds the wi-fi rings and firmware memory
          { node = "/soc@0/pci@1c08000"; dma32 = "0x4000000"; msi = [ "173" "174" "175" "176" ]; }  # pcie4, the wcn7850, SPI 141-144
        ];
      };
      yogaKc = boardKc "x1e80100" kernelArm64X1e80100DebugBuild {
        extraKexts = [
          "${kextsArm64Build}/System/Library/Extensions/IO80211Family.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQwx.kext"
          "${drmMsmArm64Build}/System/Library/Extensions/PDDRMDri.kext"
          "${drmMsmArm64Build}/System/Library/Extensions/PDDRMmsm.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomSCM.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomSMEM.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomPAS.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomGlink.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomQRTR.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomBattMgr.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomSCMI.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomTsens.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomSPMI.kext"
          "${kextsArm64Build}/System/Library/Extensions/PDQcomUCSI.kext"
        ];
        omitKexts = [
          "PDTegraSDMMC" "PDTegraUSB" "PDTegraXUSB" "PDTegraDisplay"
          "PDPowerVR" "PDSun60iDisplay" "PDSg2002SD" "PDSg2002Eth"
          "IOVirtIOFamily" "IOVirtIOGPU" "IOVirtIOBlock" "IOVirtIONet"
          "AppleUSBEHCI" "AppleUSBOHCI" "PDFBSDem" "IOGOPFramebuffer"
          # room for the wi-fi kexts: this board has no sata, allwinner sd or usb gadget port, and no hfs disk
          "RavynAHCIPort" "PDSun50iSD" "PDGadgetFamily" "PDUSBNCM" "hfs" "HFSEncodings"
          # and no serial console for serial hid input
          "PDSerialHID"
        ];
      };
      # The X1E80100 display presenter scans out the composite that the GPU renders.
      yogaNeuswcEnv = pkgs.runCommand "puredarwin-yoga-neuswc-env" { } ''
        mkdir -p $out/etc
        printf '%s\n' 'NEUSWC_LOG=/var/log/neuswc.log' > $out/etc/neuswc.env
      '';
      imageArm64YogaDesktopBuild = let rootUUID = "3f6b2d1a-8c4e-4b7f-9a2d-5e1c7b8f0a64"; in pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64Sc8280xp;
        extraPackages = imageExtraPackagesArm64Configd
          ++ lib.optional (sudoArm64Build != null) sudoArm64Build
          ++ imageExtraPackagesArm64Sc8280xp
          ++ withBoardLadybirdArm64 "x1e80100" argonDesktopSc8280xpArm64Packages
          # libGL and the rest of Mesa, where llvmpipe draws while there is no GPU driver
          ++ lib.optional (a690GlArm64Bundle != null) a690GlArm64Bundle
          ++ lib.optional (a690VkArm64Bundle != null) a690VkArm64Bundle
          ++ [ yogaNeuswcEnv adspFirmwareBuild qwzFirmwareBuild x1eGpuFirmwareBuild ];
        kc = yogaKc;
        xnuLoader = yogaLoader;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        espMB = 256;
        rootMB = 4096;
        inherit rootUUID;
        imageFileName = "puredarwin-arm64-yoga-slim7x-desktop.img";
        boardDtb = yogaDtb;
        espFirmware = map (f: "${adspFirmwareBuild}/Library/Firmware/qcom/x1e80100/LENOVO/83ED/${f}") [ "qcadsp8380.mbn" "adsp_dtbs.elf" "adspr.jsn" "adsps.jsn" "adspua.jsn" "battmgr.jsn" "cdspr.jsn" ];
        bootArgs = "debug=0x218 -nogzalloc_mode keepsyms=1 serial=0 hid-legacy-shim=1 msgbuf=1048576 boot-uuid=${lib.toUpper rootUUID} gopconsole=1 vm_compression_limit=65536 use_contiguous_hint=0";
      };
      kcArm64Sdm670Build = boardKc "sdm670" kernelArm64Sdm670Build { };
      imageExtraPackages = lib.attrValues imageExtraPackageSet;
      # image-store-minimal plus Nix and a toolchain, a PD guest that builds natively
      builderPackageSet = {
        inherit (imageExtraPackageSet)
          nix llvm bash zsh toybox file openssl curl wget libcurl-dylib libz-dylib openssh git xz unzip zip bc bzip2 bsdtar
          mandoc tcpdump
          gnumake bmake ninja cmake clang meson pkgconf gnum4 autoconf automake bison flex
          python perl migcomDarwin dsymutil libcxx-dylib libcxxabi-dylib libiconv nano xxd kc-tools-guest
          corefoundation systemConfiguration icucore libobjc;
        cctools = pd.cctools;
        sudo = pd.sudo;
      };
      imageBuilderBuild = imageStoreMinimalBuild.override {
        extraPackages = strippedExtraPackages ++ lib.attrValues builderPackageSet;
        imageFileName = "puredarwin-builder.img";
        # a native stdenv bootstrap builds LLVM several times over
        rootMB = 32768;
      };
      legacyBoot = xnu-loader.packages.${x86System}.legacy-boot.override {
        stage2Lba = 34;
      };
      imageHfsBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystem;
        extraPackages = imageExtraPackages;
        kc = kcBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        hfsprogs = pkgs.hfsprogs;
        libdmg-hfsplus = pkgs.callPackage ./pkgs/toolchain/libdmg-hfsplus.nix { };
        rootFsType = "hfs";
        imageFileName = "puredarwin-hfs.img";
        #testAudioFile = /home/vali/development/darwin/stillalive.pcm;
      };
      imageApfsBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystem;
        extraPackages = imageExtraPackages;
        kc = kcBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        libapfsrw = pd.libapfsrw;
        rootFsType = "apfs";
        imageFileName = "puredarwin-apfs.img";
      };
      imageDebugBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystem;
        extraPackages = lib.attrValues imageExtraPackageSet;
        kc = kcDebugBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        imageFileName = "puredarwin-debug.img";
      };
      imageArm64VirtBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimalRelease;
        extraPackages = imageExtraPackagesArm64;
        kc = kcArm64ReleaseBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        espMB = 64;
        rootMB = 3072;
        imageFileName = "puredarwin-arm64-virt.img";
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 pdtrace=1 serial_video_mirror=1 no_interrupt_masked_debug=1 vgpu_debug=1";
      };
      imageArm64VirtDebugBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimalRelease;
        extraPackages = imageExtraPackagesArm64;
        kc = kcArm64ReleaseBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        espMB = 64;
        rootMB = 3072;
        imageFileName = "puredarwin-debug-arm64-virt.img";
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 pdtrace=1 serial_video_mirror=1 no_interrupt_masked_debug=1 vgpu_debug=1";
      };
      imageArm64VirtWaylandBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtWayland;
        extraPackages = imageExtraPackagesArm64Nox;
        kc = kcArm64ReleaseBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        imageFileName = "puredarwin-wayland-arm64-virt.img";
        # a vCPU the host deschedules, under TCG or on a busy host, holds a lock far past the 48 ms
        # ticket lock limit, so both lock limits are 10 s
        bootArgs = "debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 -noprogress serial_video_mirror=1 vgpu_debug=1 slto_us=10000000 tlto_us=10000000";
      };
      # virt-wayland plus everything the x13s image has that is not x13s hardware, on virtio-gpu (virgl, venus)
      imageArm64VirtFullBuild = imageArm64VirtWaylandBuild.override {
        extraPackages = imageExtraPackagesArm64VirtFull;
        espMB = 64;
        rootMB = 8192;
        imageFileName = "puredarwin-arm64-virt-full.img";
      };
      # 4 KiB host pages, which Wine and FEX need for Windows page granularity
      imageArm64Virt4kWaylandBuild = imageArm64VirtWaylandBuild.override {
        kc = kcArm64Virt4kDebugBuild;
        xnuLoader = xnuLoaderArm64Virt4k;
        imageFileName = "puredarwin-wayland-arm64-virt4k.img";
      };
      # Apple M1 (t8103): the KC goes to the boot loader on its own, the disk is for Apple's NVMe and its 4 KiB blocks
      imageArm64T8103Build = imageArm64VirtWaylandBuild.override {
        kc = kcArm64T8103DebugBuild;
        extraPackages = withBoardLadybirdArm64 "t8103" imageExtraPackagesArm64Nox;
        gptBlockSize = 4096;
        python3 = pkgs.python3;
        imageFileName = "puredarwin-arm64-t8103.img";
      };
      imageArm64VirtWaylandDebugBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtWayland;
        extraPackages = imageExtraPackagesArm64Nox;
        kc = kcArm64DebugBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        imageFileName = "puredarwin-wayland-debug-arm64-virt.img";
      };
      imageArm64VirtMinimalBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimal;
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build asmjitTestArm64Build ] ++ lib.optional (elftransArm64Build != null) elftransArm64Build ++ lib.optional (elftransX86Arm64Build != null) elftransX86Arm64Build;
        kc = kcArm64DebugBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        espMB = 768;
        rootMB = 512;
        imageFileName = "puredarwin-arm64-virt-minimal.img";
        ramdiskMB = 512;
        # No rd=md0 here: this target has no useRamdisk, so nothing loads an
        # md0 and IOFindBSDRoot panics on it. The loader publishes the ext4
        # root it finds on the boot disk instead. The netboot target below is
        # the one that really boots from a ramdisk.
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 pdtrace=1 serial_video_mirror=1 no_interrupt_masked_debug=1";
      };
      # the minimal image with PDPolyglot, x86_64 programs run translated
      imageArm64VirtPdpolyglotBuild = imageArm64VirtMinimalBuild.override {
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build
          (pdpolyglotArm64Build.override {
            x86TestPrograms = [ "${pd.toybox}/bin/toybox" "${pd.plutil}/usr/bin/plutil" "${pd.xz}/bin/xz" ];
            x86Toolchain = darwinCrossToolchain;
            x86Frameworks = [ pd.foundation pd.corefoundation pd.icu ];
            x86Foundation = pd.foundation;
            x86CoreFoundation = pd.corefoundation;
            x86Objc = pd.libobjc;
            arm64Foundation = pdArm64.foundation;
            arm64CoreFoundation = pdArm64.corefoundation;
            arm64Objc = pdArm64.libobjc;
          })
          # the same tools built for arm64, to compare with
          pdArm64.foundation pdArm64.corefoundation pdArm64.icu pdArm64.plutil pdArm64.xz ];
        imageFileName = "puredarwin-arm64-virt-pdpolyglot.img";
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 pdtrace=1 serial_video_mirror=1 no_interrupt_masked_debug=1";
      };
      netbootArm64VirtMinimalBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimal;
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build asmjitTestArm64Build ] ++ lib.optional (elftransArm64Build != null) elftransArm64Build ++ lib.optional (elftransX86Arm64Build != null) elftransX86Arm64Build;
        kc = kcArm64DebugBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        netbootOnly = true;
        useRamdisk = true;
        ramdiskMB = 512;
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 pdtrace=1 serial_video_mirror=1 no_interrupt_masked_debug=1 rd=md0";
      };
      # T8010 (iPad 6). No EFI and no disk: pongoOS chainloads the kernel
      # collection and hands the same staging tree over as an ext4 ramdisk,
      # which XNU mounts as /dev/md0. netbootOnly keeps the builder from
      # assembling a partitioned disk image around it - only kernel and
      # ramdisk are ever used.
      ramdiskArm64T8010Build = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimal;
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build ];
        kc = kcArm64T8010DebugBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        netbootOnly = true;
        useRamdisk = true;
        # the pruned tree is ~98MB, mostly libicudata for CoreFoundation, leaving ~55MB to write into
        # pongoOS's 128MB upload cap and 64MB static-region cap were raised to carry it
        ramdiskMB = 160;
        # pongoOS chainloads the kernel, so the kernels and link archives go, with the headers and static
        # libraries nothing on a first boot needs
        ramdiskPrune = [
          "System/Library/Kernels"
          "include"
          "usr/include"
          "usr/local/include"
          "pd-guest-headers"
          "pd-xpc-dev"
          "lib/pkgconfig"
          "usr/lib/pkgconfig"
          "applets.txt"
        ];
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 serial_video_mirror=1 no_interrupt_masked_debug=1 rd=md0";
      };
      # the same minimal root for Inferno's s8000, md0 from the initrd
      ramdiskArm64S8000Build = ramdiskArm64T8010Build.override {
        kc = kcArm64S8000DebugBuild;
      };
      # same pruned ext4 root as T8010, for the Orange Pi Zero 3: xnu-loader carries it as ramdisk.img
      ramdiskArm64Sun50iBuild = ramdiskArm64T8010Build.override {
        kc = kcArm64Sun50iReleaseBuild;
        # room for the panfrost gl stack
        ramdiskMB = 320;
        # panfrostprobe checks the mali's drm node from the console. the configd set names the
        # emac en0 (InterfaceNamer) and runs dhcp on it (IPConfiguration, ipconfig)
        extraPackages = lib.filter (p: p != fastfetchNoGLArm64Build) imageExtraPackagesArm64Configd
          ++ lib.optional (panfrostprobeArm64Build != null) panfrostprobeArm64Build
          ++ lib.optional (sun50iGlRootArm64Bundle != null) sun50iGlRootArm64Bundle
          ++ lib.optional (sun50iDhcpArm64Bundle != null) sun50iDhcpArm64Bundle;
      };
      # the sun50i collection carries the tegra210 drivers too, plus adb over the jetson tx1's usb port
      ramdiskArm64Tegra210Build = ramdiskArm64T8010Build.override {
        kc = kcArm64Tegra210Build;
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build ]
          ++ lib.optional (pdadbdArm64Build != null) pdadbdArm64Build
          ++ lib.optional (nouveauFirmwareGm20b != null) nouveauFirmwareGm20b
          ++ lib.optional (tegra210XusbFirmware != null) tegra210XusbFirmware;
      };
      # the same root on the sd card, with mesa (nouveau and llvmpipe) and pdgltri, too big for the blob
      ramdiskArm64Tegra210SdBuild = ramdiskArm64Tegra210Build.override {
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build ]
          ++ lib.optional (pdadbdArm64Build != null) pdadbdArm64Build
          ++ lib.optional (nouveauFirmwareGm20b != null) nouveauFirmwareGm20b
          ++ lib.optional (tegra210XusbFirmware != null) tegra210XusbFirmware
          ++ lib.optional (tx1GlRootArm64Bundle != null) tx1GlRootArm64Bundle;
        ramdiskMB = 512;
      };
      # the sd root plus the argon desktop, started by launchd on the PDTegraDisplay framebuffer
      ramdiskArm64Tegra210SdDesktopBuild = ramdiskArm64Tegra210SdBuild.override (old: {
        # fastfetch for the desktop terminal, with the foundation it links and no second mesa
        extraPackages = old.extraPackages ++ lib.optional (tx1DesktopArm64Bundle != null) tx1DesktopArm64Bundle
          ++ [ fastfetchNoGLArm64Build foundationArm64Build ];
        ramdiskMB = 1536;
      });
      # mainline device trees in place of cboot's l4t tree, off by default since cboot's memory and carveout fixups are lost
      ramdiskArm64Tegra210MainlineDtbBuild = ramdiskArm64Tegra210Build.override { boardDtb = tegra210Dtb; };
      ramdiskArm64Tegra210SdMainlineDtbBuild = ramdiskArm64Tegra210SdBuild.override { boardDtb = tegra210Dtb; };
      ramdiskArm64Sc8280xpBuild = ramdiskArm64T8010Build.override {
        kc = kcArm64Sc8280xpReleaseBuild;
        xnuLoader = xnuLoaderArm64Sc8280xp;
        # PDQwx in the collection loads the wcn6855 board files for qwxvariant from here
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build qwxFirmwareBuild adrenoFirmwareBuild ]
          ++ lib.optional (a690GlArm64Bundle != null) a690GlArm64Bundle;
        ramdiskMB = 448;
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=0 rd=md0 hid-legacy-shim=1 qwxvariant=LE_X13S";
      };
      # the pixel 3a (sdm670): the sc8280xp kernel and collection, whose kernel hardcodes nothing past the arm
      # architecture's own timer interrupt, on the screen the bootloader leaves lit
      ramdiskArm64Sdm670Build = ramdiskArm64Sc8280xpBuild.override {
        kc = kcArm64Sdm670Build;
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build ];
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 rd=md0 hid-legacy-shim=1";
      };
      # the upstream pixel 3a device trees (sargo, and bonito-tianma for the 3a xl), built here from the devicetree-rebasing mirror and never kept in the tree
      sdm670Dtb = board: pkgs.runCommand "puredarwin-dtb-sdm670-google-${board}" {
        src = pkgs.fetchgit {
          url = "https://git.kernel.org/pub/scm/linux/kernel/git/devicetree/devicetree-rebasing.git";
          rev = "765d590c63386d13351a62d919326b99841cdc7d";
          sparseCheckout = [ "src/arm64/qcom" "include" ];
          hash = "sha256-4DuPhmB5bN408cvCin9mHAyjQbwF9GUDt+Ih6qJkgaI=";
        };
        nativeBuildInputs = [ pkgs.dtc pkgs.stdenv.cc ];
      } ''
        cd $src
        cpp -nostdinc -undef -x assembler-with-cpp -D__DTS__ -I include -I src/arm64/qcom -I src/arm64 \
          src/arm64/qcom/sdm670-google-${board}.dts > $TMPDIR/board.dts
        mkdir -p $out
        dtc -q -I dts -O dtb -o $out/board.dtb $TMPDIR/board.dts
      '';
      # an android boot image for fastboot boot: the loader's linux Image with the dtb appended, and a cpio of the
      # collection, the boot-args and the root image, the header as pmaports' sargo deviceinfo gives it. ram only
      bootimgArm64Sdm670 = board: pkgs.runCommand "puredarwin-bootimg-arm64-sdm670-${board}" {
        nativeBuildInputs = [ pkgs.android-tools pkgs.cpio pkgs.gzip ];
      } ''
        mkdir -p root/EFI/BOOT $out
        cp ${kcArm64Sdm670Build}/kernel root/EFI/BOOT/kernel
        # gopconsole: the kernel log follows the loader's on the splash framebuffer, the uart needs a usb-c debug cable
        printf '%s' ${lib.escapeShellArg "-v debug=0x218 -nogzalloc_mode keepsyms=1 rd=md0 hid-legacy-shim=1 gopconsole=1"} > root/EFI/BOOT/boot-args.txt
        gzip -9n < ${ramdiskArm64Sdm670Build}/ramdisk.img > root/ramdisk.img.gz
        (cd root && find EFI ramdisk.img.gz | sort | cpio -o -H newc --reproducible --quiet) > initrd.cpio
        # the sdm670 loader: its Image header says text_offset 0x80000, the 3a's ABL refuses a boot image whose
        # kernel says 0 ("Error verifying the received boot.img: Invalid Parameter"), the v0 header is fine
        gzip -9n < ${xnu-loader.packages.${system}.kernel-arm64-sdm670}/boot/xnu-loader.Image > Image.gz
        cat Image.gz ${sdm670Dtb board}/board.dtb > Image.gz-dtb
        mkbootimg --kernel Image.gz-dtb --ramdisk initrd.cpio --pagesize 4096 --base 0x00000000 \
          --kernel_offset 0x00008000 --ramdisk_offset 0x01000000 --second_offset 0x00000000 \
          --tags_offset 0x00000100 --cmdline "" -o $out/puredarwin-sdm670-${board}.img
      '';
      # X13s disk image: ESP + read-write root on the boot stick, no ramdisk
      imageArm64Sc8280xpBuild = let rootUUID = "5c8a1f3e-2b7d-4e91-a6c4-0d3f8e2b9a17"; in pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64Sc8280xp;
        # the configd set, so configd runs: IONetworkStack holds a new interface unnamed
        # until configd's InterfaceNamer names it, so without it PDQwx's 802.11 interface never
        # became enN (wifiutil: no Wi-Fi hardware), and IPConfiguration is what runs dhcp
        # sudo: the default account is an admin with no root password to su to (image.nix sudoers)
        extraPackages = imageExtraPackagesArm64Configd ++ [ qwxFirmwareBuild adrenoFirmwareBuild ]
          ++ lib.optional (sudoArm64Build != null) sudoArm64Build
          # the generic image's tools and libraries (toolchain, networking, gtk), then the whole argon
          # desktop, msm builds where they draw; the a690 bundles below go in after both
          ++ imageExtraPackagesArm64Sc8280xp
          ++ argonDesktopSc8280xpArm64Packages
          ++ lib.optional (a690GlArm64Bundle != null) a690GlArm64Bundle
          # the vulkan drivers, loader and vulkaninfo: the disk image only, the ramdisk has no room (V4)
          ++ lib.optional (a690VkArm64Bundle != null) a690VkArm64Bundle
          # the vulkan cts (deqp-vk) and its runner, v5-cts.sh, 455 MB
          ++ lib.optional (a690CtsArm64Bundle != null) a690CtsArm64Bundle
          ++ lib.optional (argonMsmArm64Bundle != null) argonMsmArm64Bundle;
        kc = kcArm64Sc8280xpReleaseBuild;
        xnuLoader = xnuLoaderArm64Sc8280xp;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        espMB = 256;
        rootMB = 2048;
        inherit rootUUID;
        imageFileName = "puredarwin-arm64-sc8280xp.img";
        # the device tree goes on the esp as EFI/BOOT/board.dtb, an all in one image with nothing to copy by hand
        boardDtb = x13sDtb;
        # csr-active-config=0x20 (xnu-loader's lp-sip0) opens dtrace up to fbt/sdt, dtrace_kernel_symbol_mode=1
        # has the kernel give fbt its own symbols
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=0 hid-legacy-shim=1 msgbuf=1048576 boot-uuid=${lib.toUpper rootUUID} qwxvariant=LE_X13S pdmsmfb=1 csr-active-config=0x20 dtrace_kernel_symbol_mode=1";
      };
      imageArm64Bcm2837Build = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimal;
        # fastfetch needs libFoundation, which the minimal base system does not
        # carry; the no-GL build is the one that does not also want Mesa.
        extraPackages = [
          zshArm64Build libiconvArm64Build toyboxArm64Build
          fastfetchNoGLArm64Build foundationArm64Build vmprobeArm64Build
        ];
        kc = kcArm64Bcm2837ReleaseBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        imageFileName = "puredarwin-rpi3.img";
        espMB = 64;
        rootMB = 1024;
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=1 no_interrupt_masked_debug=1";
      };
      imageArm64VirtMinimalReleaseBuild = pkgs.callPackage ../image.nix {
        baseSystem = splitBaseSystemArm64VirtMinimalRelease;
        extraPackages = [ zshArm64Build libiconvArm64Build toyboxArm64Build ];
        kc = kcArm64ReleaseBuild;
        xnuLoader = xnuLoaderArm64;
        apfsprogs = pkgs.apfsprogs;
        efiBinary = "BOOTAA64.EFI";
        espMB = 64;
        rootMB = 512;
        imageFileName = "puredarwin-arm64-virt-minimal-release.img";
        bootArgs = "-v serial=3 ahci_debug=1 kext=0xffff io=0xffff";
      };
      # Wayland image: Xwayland is the only X on it, for X11 programs that people bring. No X client and no X
      # client library, anything that links libX11/libxcb either gets dropped here or is rebuilt from a
      # *NoxBuild variant below.
      waylandOnlyDroppedPackages = [
        # the X servers that need a screen of their own
        "xorg" "xvfb"
        # X clients and X-only WM/session bits
        "xeyes" "xclock" "xcalc" "xmessage" "xterm" "dmenu"
        "i3" "i3status" "startup-notification"
        "iceauth" "xrdb" "xrandr" "xinit"
        # dillo is FLTK/X11. Wine stays, its default driver is winemac.drv, AppKit windows in Argon
        "dillo"
        # X client libraries (both the static and -shared flavours)
        "libX11" "libxcb" "libxcb-util" "libxcb-keysyms" "libxcb-wm"
        "libxcb-render-util" "libxcb-image" "libxcb-cursor" "xcb-util-xrm"
        "libXau" "libXdmcp" "libXext" "libXrender" "libXfixes" "libXcursor"
        "libXrandr" "libXft" "libICE" "libSM" "libXinerama" "libXres"
        "libXcomposite" "libXdamage" "libXpresent"
        "libx11-locale"
        "libX11-shared" "libxcb-shared" "libXau-shared" "libXdmcp-shared"
        "libXext-shared" "libXrender-shared" "libXfixes-shared" "libXi-shared"
        "libXcursor-shared" "libXrandr-shared" "libXxf86vm-shared"
        # Xfce is an X11 desktop end to end
        "libxfce4util" "xfconf" "libwnck" "libxfce4ui" "xfwm4"
        "libxfce4windowing" "garcon" "exo" "xfce4-session" "xfce4-panel"
        "xfdesktop" "xfce4-appfinder" "thunar" "xfce4-settings" "vte"
        "xfce4-terminal"
      ];
      waylandOnlyExtraPackageSet =
        (removeAttrs imageExtraPackageSet waylandOnlyDroppedPackages)
        // {
          wlroots = pd.wlrootsNox;
          iosurface-tests = pd."iosurface-tests";
          sway = pd.swayNox;
          gtk3 = pd.gtk3Nox;
          gtk-layer-shell = pd.gtkLayerShellNox;
          cairo = pd.cairoNox;
          pango = pd.pangoNox;
          libepoxy = pd.libepoxyNox;
          fastfetch = pd.fastfetchNox;
          harfbuzz = pd.harfbuzzNox;
          at-spi2-core = pd.atspi2CoreNox;
          cairo-gobject = pd.cairoGobjectNox;
          xkbcommon = pd.xkbcommonNox;
          foot = pd.foot;
          fcft = pd.fcft;
          tllist = pd.tllist;
          pd-epoll-shim = pd.epollShim;
          dbus = pd.dbusNox;
          # the one mesa with every gpu driver, the loader picks by render node, else virgl or llvmpipe
          mesa = mesaDefaultBuild;
          libdrm-gpu = pd.libdrmAmdgpu;
          libelf = pd.libelf;
    glu = pd.gluNox;
          opengl-framework = pd.openglFrameworkNox;
          mesa-demos = pd.mesaDemosNox;
          librsvg = pd.librsvgNox;
        };
      # the desktop session: neuswc with pdwm, the AppKit apps and org.puredarwin.argon to start them
      waylandDesktopPackages = lib.filter lib.isDerivation ([
          pd.localeData pd.foundation pd.freetype2 pd.fontconfig pd.libpng pd.libjpeg pd.zlib
          pd.xvfbFonts pd.pdsurface pd.onyx2d pd.coregraphics pd.coretext
          pd.wayland pd.xkbcommonNox pd.xkeyboardConfig pd.xlibLocale pd.neuswc
          # openal after the app frameworks, whose OpenAL has no device and no source calls
          pd.quartzcore pd.corevideo pd.applicationservices pd.windowserver pd.appkit pd.coredata pd.cocoa pd.appFrameworks pd.openal pd.carbon pd.mpsNox
          pd.openglFrameworkNox mesaDefaultBuild pd.libdrmAmdgpu pd.libva pd.libelf pd.gluNox llvmCrossBuild pd.llvmDrivers pd.pdVirglShim
          pd.terminal pd.menubar pd.pddecor pd.loginwindow pd.libpdaccounts pd.fingerprintd pd.dock pd.finder pd."system-information" pd.calculator pd.settings pd."argon-session" psOnlyBuild diagToolsBuild pd.displaymode pd.brightness pd.acpitables
          # the built-in utilities: text editor, activity, logs, image viewer, screenshot and disks
        ] ++ utilityAppBuilds ++ [
          # Inter and the other system faces the window chrome and menu bar are drawn in
          pd.systemFonts
          # the mime database glib reads, so gtk and webkit can tell what a file or response is
          pd."shared-mime-info"
          # something full-screen to run in it
          pd.ncurses pd.nano pd.fastfetchNox
          # sudo for the admin accounts, image.nix writes sudoers and sets the setuid bit
          pd.sudo
          # vulkan on the host gpu with PUREDARWIN_VM_VENUS=1 (venus virtio-gpu)
          pd.vulkanLoaderNox mesaVenusWaylandBuild pd."pd-metal-surface" pd.libdrmVirtgpu pd.vulkanToolsNox pd.venusTestsNox
          # the Metal demos: pdmtl and Indium tests (metal-pd), Metal.framework (metal-objc), Apple's samples
          pd.glfw pd.metalPdNox pd.metalObjcPdNox pd.metalAppleSamplesNox pd.spirvCross
          # mslc compiles newLibraryWithSource: on a cache miss, through the image clang
          pd."mslc-pd"
          # eglinfo and peglgears, to tell a gpu GL apart from the compositor on testers machines
          pd.mesaDemosNox
      ]);
      imageWaylandBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystemWayland;
        # the same desktop session as image-wayland-minimal, over the full userland
        # Ladybird is the browser
        # and the wifi firmware full has, without it no realtek, intel or qualcomm card joined a network here
        extraPackages = lib.unique (lib.attrValues waylandOnlyExtraPackageSet
          ++ map (p: if p == pd.neuswc then pd.neuswcXwayland else p) waylandDesktopPackages
          ++ gpuDefaultPackages ++ [ pdkextFiles pd.ladybird-app pd.sdl2 pd.ffmpeg ]
          # arm64 programs run translated
          ++ lib.optional (pdpolyglotA64Build != null) pdpolyglotA64Build
          ++ [ rtw89FirmwareBuild rtw88FirmwareBuild rtwnFirmwareBuild iwnFirmwareBuild runFirmwareBuild qwxFirmwareBuild brcmFirmwareBuild ]);
        kc = kcGpuBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        # room for a Linux system with Steam beside the desktop, and still an image for a 16 GB stick
        rootMB = 14000;
        imageFileName = "puredarwin-wayland.img";
        bootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 gen9_debug=1 ahci_debug=1 csr-active-config=0x23 dtrace_kernel_symbol_mode=1 pdnouveau=2";
      };
      # image-wayland with the system tree copied into the root, the layout before the store, to compare against
      imageWaylandCopiedBuild = imageWaylandBuild.override {
        nixStore = false;
        imageFileName = "puredarwin-wayland-copied.img";
      };
      # image-wayland with its generation's dyld shared cache, to measure what the cache buys
      imageWaylandCacheBuild = imageWaylandBuild.override {
        sharedCache = true;
        inherit pdCacheBuilder;
        imageFileName = "puredarwin-wayland-cache.img";
      };
      # the system tree without kernel, kexts, kernel collections, firmware and boot files, for pdlinux
      # Mesa and the Vulkan loader are the ones with the X11 window system platforms next to Wayland, and the X client
      # libraries they link, for the windows of a WindowServer that runs on a host X display
      systemTreeUserland = (imageWaylandBuild.override {
        baseSystem = splitBaseSystemWaylandUserland;
        extraPackages = map (p: if p == mesaDefaultBuild then mesaGpuX11 else if p == pd.vulkanLoaderNox then vulkanLoaderX11 else p)
          (lib.unique (lib.attrValues (removeAttrs waylandOnlyExtraPackageSet pdlinuxDroppedPackages) ++ lib.remove pd.nano waylandDesktopPackages))
          ++ [ pd.libX11SharedBuild pd.libxcbSharedBuild pd.libXauSharedBuild pd.libXdmcpSharedBuild pd.libXextSharedBuild
               pd.libXrenderSharedBuild pd.libXrandrSharedBuild pd.libXxf86vm pd.libxshmfence ];
      }).systemTree;
      # the tree pdlinux runs on: a copy without the files only a build needs (headers, static and libtool archives,
      # pkg-config, cmake, *-config scripts), with the store paths left in the rest blanked, as the guest never opens
      # them and they would hold the build tools in the closure. cli drops the GUI stack too
      pdlinuxRuntimeTree = { name, cli ? false }: pkgs.runCommand name { nativeBuildInputs = [ pkgs.removeReferencesTo ]; } (''
        cp -a ${systemTreeUserland} $out
        chmod -R u+w $out
        cd $out
        rm -rf usr/include include lib/pkgconfig usr/lib/pkgconfig share/pkgconfig usr/share/pkgconfig lib/cmake usr/lib/cmake \
          share/aclocal usr/share/aclocal share/gdb ninja.log usr/lib/python3.13/config-3.13-darwin
        find . \( -name '*.a' -o -name '*.la' \) -type f -delete
        # a default account for the apps that run as a user, UID 501 in staff, as the first account macOS makes
        grep -q ':501:' etc/passwd || {
          echo 'user:*:501:20:User:/Users/user:/bin/zsh' >> etc/passwd
          echo 'user:*:501:20::0:0:User:/Users/user:/bin/zsh' >> etc/master.passwd
          mkdir -p Users/user
        }
        # sudo, for a single-user runtime without passwords: root, the admin group and the default user run anything as
        # anyone. The store keeps no setuid bit, so pdlinux reads the programs that run as root from /etc/pdlinux-setuid
        cp -a ${pd.sudo}/usr/. usr/
        chmod -R u+w usr
        grep -q "^admin:" etc/group || echo 'admin:*:80:user' >> etc/group
        mkdir -p etc/sudoers.d
        printf '%s\n' 'Defaults !lecture, !mail_badpass, !use_pty' 'root ALL=(ALL) NOPASSWD: ALL' \
          '%admin ALL=(ALL) NOPASSWD: ALL' 'user ALL=(ALL) NOPASSWD: ALL' > etc/sudoers
        chmod 440 etc/sudoers
        printf '%s\n' /usr/bin/sudo > etc/pdlinux-setuid
        for f in bin/*-config usr/bin/*-config; do
          [ ! -f "$f" ] || ! head -c 2 "$f" | grep -q '#!' || rm -f "$f"
        done
      '' + lib.optionalString cli ''
        rm -rf Applications usr/lib/swift usr/lib/python3.13 usr/libexec/mslc* usr/libexec/argon-session usr/libexec/gui-session \
          "System/Library/Desktop Pictures" "Library/User Pictures"
        for f in AppKit Cocoa QuartzCore Quartz Metal MetalKit MetalPerformanceShaders OpenGL GLKit WebKit SafariServices \
          AVFoundation AVFAudio MediaPlayer Photos QTKit QuickLookUI QuickLookThumbnailing ScreenCaptureKit Vision CoreML \
          GameController GameKit ModelIO SecurityInterface OSAKit Carbon Tcl CoreImage VideoToolbox; do
          rm -rf System/Library/Frameworks/$f.framework
        done
        rm -f usr/lib/libLLVM*.dylib usr/lib/libclang*.dylib usr/lib/libgallium-*.dylib usr/lib/libvulkan_*.dylib \
          usr/lib/libpython3* usr/bin/python3* usr/bin/sway* usr/bin/vkcube* usr/bin/eglinfo usr/bin/peglgears \
          lib/libgtk-3* lib/libgdk-3* lib/libwlroots* lib/librsvg* usr/lib/libfcft*
      '' + ''
        refs=$(grep -rhoa '/nix/store/[a-z0-9]\{32\}-' . | sort -u | sed 's|-$|-x|') || true
        targets=()
        for r in $refs; do targets+=(-t "$r"); done
        if [ ''${#targets[@]} -gt 0 ]; then
          grep -rlaZ /nix/store/ . | xargs -0 -r remove-references-to "''${targets[@]}"
        fi
      '');
      pdlinuxTreeFull = pdlinuxRuntimeTree { name = "pdlinux-system-tree"; };
      pdlinuxTreeCli = pdlinuxRuntimeTree { name = "pdlinux-system-tree-cli"; cli = true; };
      # the command-line programs on libSystem alone: the cli tree without frameworks, fonts, icu and the desktop's
      # data, then every Mach-O file that loads a library that is gone, until none is left
      pdlinuxTreeBase = pkgs.runCommand "pdlinux-system-tree-base" { nativeBuildInputs = [ pkgs.llvmPackages.llvm pkgs.python3 ]; } ''
        cp -a ${pdlinuxTreeCli} $out
        chmod -R u+w $out
        cd $out
        rm -rf System/Library/Frameworks System/Library/PrivateFrameworks System/Library/Fonts Library/Fonts usr/lib/libicu* \
          share/icons share/gtk-3.0 share/locale share/doc usr/share/mime usr/share/cmake-* usr/share/info share/fonts usr/share/fonts \
          lib/*.dylib usr/lib/clang usr/lib/meson usr/lib/tcl8.6 usr/lib/libFoundation* usr/lib/libCoreFoundation* \
          usr/lib/libWindowServer* usr/lib/libEGL* usr/lib/libGL* usr/lib/libIOKitCF* usr/lib/libPDSurface* usr/lib/libpd_virgl_shim* \
          usr/lib/libfontconfig* usr/lib/libfreetype* usr/lib/libcroco* usr/lib/libspirv* usr/lib/libgbm* usr/lib/libwayland* usr/lib/libxkb*
        python3 - <<'EOF'
        import os, subprocess
        deps = {}
        for top, dirs, files in os.walk("."):
            for n in files:
                f = os.path.join(top, n)
                if os.path.islink(f):
                    continue
                with open(f, "rb") as h:
                    magic = h.read(4)
                if magic not in (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe"):
                    continue
                out = subprocess.run(["llvm-objdump", "--macho", "--dylibs-used", f], capture_output=True, text=True).stdout
                deps[f] = [l.strip().split(" (")[0] for l in out.splitlines()
                           if l.startswith("\t") and l.strip().startswith("/") and "weak)" not in l]
        def present(d):
            # links with a guest path as their target are followed inside the tree
            p = "." + d
            for _ in range(40):
                if not os.path.islink(p):
                    return os.path.exists(p)
                t = os.readlink(p)
                p = "." + t if t.startswith("/") else os.path.join(os.path.dirname(p), t)
            return False
        gone = set()
        changed = True
        while changed:
            changed = False
            for f, ds in deps.items():
                if f in gone:
                    continue
                if not all(present(d) for d in ds):
                    gone.add(f)
                    os.remove(f)
                    changed = True
        print(len(gone), "files dropped for missing libraries")
        EOF
        find . -depth -type d -empty -delete
      '';
      # a larger tree as the files a smaller one does not have, so each tier is its own store path
      pdlinuxTreeExtra = name: big: small: pkgs.runCommand name { } ''
        cp -a ${big} $out
        chmod -R u+w $out
        cd ${small}
        find . \( -type f -o -type l \) -print0 | (cd $out && xargs -0 rm -f)
        find $out -depth -type d -empty -delete
        mkdir -p $out
      '';
      # payloads the pdlinux desktop does not use: wine and its helpers, dxvk, and the in-guest development tools
      # (clang stays, mslc compiles Metal shaders through it)
      pdlinuxDroppedPackages = [ "xwayland" "xkbcomp" "libxcvt" "libxshmfence" "wine" "winetricks" "cabextract" "dxvk" "kc-tools-guest" "dsymutil" "migcomDarwin" "cctools" "python" "perl" "nano" "pd-selftest" "nsalert-test" ];
      # meta.license and the WHENCE licence files of a firmware package made from linux-firmware
      linuxFirmwareLicence = pkgs.callPackage ./licences/linux-firmware.nix { };
      # wifi firmware the drivers load from /Library/Firmware/<driver>, kept out
      # of the kernel collection and the kext bundles
      rtw89FirmwareBuild = pkgs.runCommand "puredarwin-rtw89-firmware" (linuxFirmwareLicence [ "LICENCE.rtlwifi_firmware.txt" ]) ''
        fw=$out/Library/Firmware/rtw89
        mkdir -p $fw
        for f in rtw8851b_fw rtw8852a_fw rtw8852b_fw-1 rtw8852bt_fw rtw8852c_fw-2 rtw8922a_fw-4; do
          src=${pkgs.linux-firmware}/lib/firmware/rtw89/$f.bin
          if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o $fw/$f.bin
          elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > $fw/$f.bin
          else cp -L "$src" $fw/$f.bin
          fi
        done
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.rtlwifi_firmware.txt $fw/LICENCE.rtlwifi_firmware.txt
      '';
      rtw88FirmwareBuild = pkgs.runCommand "puredarwin-rtw88-firmware" (linuxFirmwareLicence [ "LICENCE.rtlwifi_firmware.txt" ]) ''
        fw=$out/Library/Firmware/rtw88
        mkdir -p $fw
        for f in rtw8723d_fw rtw8821c_fw rtw8822b_fw rtw8822c_fw rtw8822c_wow_fw; do
          src=${pkgs.linux-firmware}/lib/firmware/rtw88/$f.bin
          if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o $fw/$f.bin
          elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > $fw/$f.bin
          else cp -L "$src" $fw/$f.bin
          fi
        done
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.rtlwifi_firmware.txt $fw/LICENCE.rtlwifi_firmware.txt
      '';
      # realtek usb wifi firmware for PDFBSDrtwn from linux-firmware, under the names rtwn asks for
      rtwnFirmwareBuild = pkgs.runCommand "puredarwin-rtwn-firmware" (linuxFirmwareLicence [ "LICENCE.rtlwifi_firmware.txt" ]) ''
        fw=$out/Library/Firmware
        mkdir -p $fw
        while read name src; do
          from=${pkgs.linux-firmware}/lib/firmware/$src
          if [ -e "$from.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$from.zst" -o $fw/$name
          elif [ -e "$from.xz" ]; then ${pkgs.xz}/bin/xz -dc "$from.xz" > $fw/$name
          elif [ -e "$from" ]; then cp -L "$from" $fw/$name
          else echo "rtwn firmware: no $src in linux-firmware" >&2; exit 1
          fi
        done <<EOF
        rtwn-rtl8188eufw rtlwifi/rtl8188eufw.bin
        rtwn-rtl8192cfwT rtlwifi/rtl8192cufw_TMSC.bin
        rtwn-rtl8192cfwU rtlwifi/rtl8192cufw_A.bin
        rtwn-rtl8192eufw rtlwifi/rtl8192eu_nic.bin
        rtwn-rtl8723bufw rtlwifi/rtl8723bu_nic.bin
        rtwn-rtl8812aufw rtw88/rtw8812a_fw.bin
        rtwn-rtl8821aufw rtw88/rtw8821a_fw.bin
        EOF
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.rtlwifi_firmware.txt $fw/LICENCE.rtwn_firmware.txt
      '';
      # rt2870.bin for PDFBSDrun, as the runfw image firmware(9) asks for: rt2870 in its first 4 KB, rt3071 in the rest
      # intel 1000 to 6000 series firmware for PDFBSDiwn from linux-firmware, under the names iwn asks for
      iwnFirmwareBuild = pkgs.runCommand "puredarwin-iwn-firmware" (linuxFirmwareLicence [ "LICENCE.iwlwifi_firmware" ]) ''
        fw=$out/Library/Firmware
        mkdir -p $fw
        while read name src; do
          from=${pkgs.linux-firmware}/lib/firmware/$src
          if [ -e "$from.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$from.zst" -o $fw/$name
          elif [ -e "$from.xz" ]; then ${pkgs.xz}/bin/xz -dc "$from.xz" > $fw/$name
          elif [ -e "$from" ]; then cp -L "$from" $fw/$name
          else echo "iwn firmware: no $src in linux-firmware" >&2; exit 1
          fi
        done <<EOF
        iwn100fw iwlwifi-100-5.ucode
        iwn105fw iwlwifi-105-6.ucode
        iwn135fw iwlwifi-135-6.ucode
        iwn1000fw iwlwifi-1000-5.ucode
        iwn2000fw iwlwifi-2000-6.ucode
        iwn2030fw iwlwifi-2030-6.ucode
        iwn5000fw iwlwifi-5000-5.ucode
        iwn5150fw iwlwifi-5150-2.ucode
        iwn6000fw iwlwifi-6000-4.ucode
        iwn6000g2afw iwlwifi-6000g2a-6.ucode
        iwn6000g2bfw iwlwifi-6000g2b-6.ucode
        iwn6050fw iwlwifi-6050-5.ucode
        EOF
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.iwlwifi_firmware $fw/LICENCE.iwn_firmware
      '';
      runFirmwareBuild = pkgs.runCommand "puredarwin-run-firmware" (linuxFirmwareLicence [ "LICENCE.ralink-firmware.txt" ]) ''
        fw=$out/Library/Firmware
        mkdir -p $fw
        from=${pkgs.linux-firmware}/lib/firmware/rt2870.bin
        if [ -e "$from.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$from.zst" -o $fw/runfw
        elif [ -e "$from.xz" ]; then ${pkgs.xz}/bin/xz -dc "$from.xz" > $fw/runfw
        else cp -L "$from" $fw/runfw
        fi
        [ "$(stat -c %s $fw/runfw)" = 8192 ] || { echo "runfw is not 8 KB" >&2; exit 1; }
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.ralink-firmware.txt $fw/LICENCE.runfw.txt
      '';
      # WCN6855 firmware for PDQwx from linux-firmware, under the names qwx(4) asks for
      qwxFirmwareBuild = pkgs.runCommand "puredarwin-qwx-firmware" (linuxFirmwareLicence [ "LICENSE.QualcommAtheros_ath10k" "ath11k/WCN6855/hw2.0/Notice.txt" ]) ''
        fw=$out/Library/Firmware/qwx
        mkdir -p $fw
        dir=${pkgs.linux-firmware}/lib/firmware/ath11k/WCN6855
        for rev in hw2.0 hw2.1; do
          for f in amss m3 board-2 regdb; do
            src=$dir/$rev/$f.bin
            dst=$fw/qwx-wcn6855-$rev-$f
            # hw2.1 mostly shares hw2.0's files, a link keeps one copy in the image
            if [ $rev = hw2.1 ] && [ "$(readlink -f "$src")" = "$(readlink -f "$dir/hw2.0/$f.bin")" ]; then
              ln -s qwx-wcn6855-hw2.0-$f "$dst"
            elif [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o "$dst"
            elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > "$dst"
            elif [ -e "$src" ]; then cp -L "$src" "$dst"
            fi
          done
        done
        cp -L $dir/hw2.0/Notice.txt $fw/Notice.WCN6855.txt
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENSE.QualcommAtheros_ath10k $fw/ 2>/dev/null || \
          cp ${pkgs.linux-firmware.src}/LICENSE.QualcommAtheros_ath10k $fw/
      '';
      # BCM43602 firmware for PDBwfm from linux-firmware. The board's nvram, brcmfmac43602-pcie.txt
      # beside it, is not in linux-firmware
      brcmFirmwareBuild = pkgs.runCommand "puredarwin-brcm-firmware" (linuxFirmwareLicence [ "LICENCE.broadcom_bcm43xx" ]) ''
        fw=$out/Library/Firmware/brcm
        mkdir -p $fw
        src=${pkgs.linux-firmware}/lib/firmware/brcm/brcmfmac43602-pcie.bin
        dst=$fw/brcmfmac43602-pcie.bin
        if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o "$dst"
        elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > "$dst"
        else cp -L "$src" "$dst"
        fi
        cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.broadcom_bcm43xx $fw/
      '';
      # WCN7850 firmware for PDQwx from linux-firmware, under the names qwz(4) asks for
      qwzFirmwareBuild = pkgs.runCommand "puredarwin-qwz-firmware" (linuxFirmwareLicence [ "LICENSE.qcom" "NOTICE.qcom" "ath12k/WCN7850/hw2.0/Notice.txt" ]) ''
        fw=$out/Library/Firmware/qwz
        mkdir -p $fw
        dir=${pkgs.linux-firmware}/lib/firmware/ath12k/WCN7850/hw2.0
        for f in amss m3 board-2; do
          src=$dir/$f.bin
          dst=$fw/qwz-wcn7850-hw2.0-$f
          if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o "$dst"
          elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > "$dst"
          elif [ -e "$src" ]; then cp -L "$src" "$dst"
          else echo "no $f.bin for the wcn7850" >&2; exit 1
          fi
        done
        if [ -e $dir/Notice.txt.zst ]; then ${pkgs.zstd}/bin/zstd -dqf $dir/Notice.txt.zst -o $fw/Notice.WCN7850.txt
        else cp -L $dir/Notice.txt $fw/Notice.WCN7850.txt
        fi
        for l in LICENSE.qcom NOTICE.qcom; do
          cp ${pkgs.linux-firmware.src}/LICENSES/$l $fw/ 2>/dev/null || cp ${pkgs.linux-firmware.src}/$l $fw/
        done
      '';
      # adreno a690: a660 sqe and gmu images and lenovo's zap shader, under LICENSE.qcom
      # qcvss8280.mbn is the x13s's video decoder firmware for PDQcomIris, from the same folder and licence
      adrenoFirmwareBuild = pkgs.runCommand "puredarwin-adreno-firmware" (linuxFirmwareLicence [ "LICENSE.qcom" "NOTICE.qcom" ]) ''
        fw=$out/Library/Firmware/qcom
        mkdir -p $fw/sc8280xp/LENOVO/21BX
        for f in a660_sqe.fw a660_gmu.bin sc8280xp/LENOVO/21BX/qcdxkmsuc8280.mbn sc8280xp/LENOVO/21BX/qcvss8280.mbn; do
          src=${pkgs.linux-firmware}/lib/firmware/qcom/$f
          if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o $fw/$f
          elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > $fw/$f
          else cp -L "$src" $fw/$f
          fi
        done
        for l in LICENSE.qcom NOTICE.qcom; do
          cp ${pkgs.linux-firmware.src}/LICENSES/$l $fw/ 2>/dev/null || cp ${pkgs.linux-firmware.src}/$l $fw/
        done
      '';
      # adreno x1-85 of the yoga slim 7x: gen70500 sqe and gmu images and lenovo's zap shader, under LICENSE.qcom
      x1eGpuFirmwareBuild = pkgs.runCommand "puredarwin-x1e-gpu-firmware" (linuxFirmwareLicence [ "LICENSE.qcom" "NOTICE.qcom" ]) ''
        fw=$out/Library/Firmware/qcom
        mkdir -p $fw/x1e80100/LENOVO/83ED
        for f in gen70500_sqe.fw gen70500_gmu.bin x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn; do
          src=${pkgs.linux-firmware}/lib/firmware/qcom/$f
          if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o $fw/$f
          elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > $fw/$f
          else cp -L "$src" $fw/$f
          fi
        done
        for l in LICENSE.qcom NOTICE.qcom; do
          cp ${pkgs.linux-firmware.src}/LICENSES/$l $fw/ 2>/dev/null || cp ${pkgs.linux-firmware.src}/$l $fw/
        done
      '';
      # adsp firmware of the yoga slim 7x (lenovo 83ED), under LICENSE.qcom
      adspFirmwareBuild = pkgs.runCommand "puredarwin-adsp-firmware" (linuxFirmwareLicence [ "LICENSE.qcom" "NOTICE.qcom" ]) ''
        fw=$out/Library/Firmware/qcom
        mkdir -p $fw/x1e80100/LENOVO/83ED
        for f in x1e80100/LENOVO/83ED/qcadsp8380.mbn x1e80100/LENOVO/83ED/adsp_dtbs.elf \
          x1e80100/LENOVO/83ED/adspr.jsn x1e80100/LENOVO/83ED/adsps.jsn x1e80100/LENOVO/83ED/adspua.jsn \
          x1e80100/LENOVO/83ED/battmgr.jsn x1e80100/LENOVO/83ED/cdspr.jsn; do
          src=${pkgs.linux-firmware}/lib/firmware/qcom/$f
          if [ -e "$src.zst" ]; then ${pkgs.zstd}/bin/zstd -dqf "$src.zst" -o $fw/$f
          elif [ -e "$src.xz" ]; then ${pkgs.xz}/bin/xz -dc "$src.xz" > $fw/$f
          else cp -L "$src" $fw/$f
          fi
        done
        for l in LICENSE.qcom NOTICE.qcom; do
          cp ${pkgs.linux-firmware.src}/LICENSES/$l $fw/ 2>/dev/null || cp ${pkgs.linux-firmware.src}/$l $fw/
        done
      '';
      strippedExtraPackages = lib.filter lib.isDerivation (
        [
          rtw89FirmwareBuild
          rtw88FirmwareBuild
          rtwnFirmwareBuild
          iwnFirmwareBuild
          runFirmwareBuild
          qwxFirmwareBuild
          brcmFirmwareBuild
          adrenoFirmwareBuild
          pd.localeData
          pd.corefoundation
          pd.icu
          pd.libcxxabiDylib
          pd.libcxxDylib
          pd.libobjc
        ]
        ++ [
          pd.zsh
          pd.toybox
          pd.libiconv
          pd.iokit
          pd.coreservices
          pd.libcxxTest
          pd.objcTest
          pd.foundation
          # x86 CoreFoundation.framework binary (Foundation + CF re-export) and Versions/C paths
          pd."framework-compat"
          # Tcl.framework, which Hex Fiend links
          pd.tcl
          # /usr/lib/swift, for the Swift programs
          pd.swiftRuntime
          pd.swiftSupplemental
          pd.swiftFoundation
          pd.swiftFoundationOverlay
          pd.swiftFrameworks
          pd.swiftui
          pd.charts
          pd.appintents
          pd.cryptokit
          pd.swiftSystem
          # elftrans, which runs Linux x86_64 ELF programs
          pd.elftrans
          pd.tzdata
          pd.audiotoolbox
          pd.openal
          pd.javascriptcore
          pd.pcmplay
          pd.coreaudiod
          pd.crashreporterd
          pd.carbon
          pd.iosurface
          pd.security
          pd.symptomReporter
          pd.systemConfiguration
          pd.diskArbitration
          pd.ioreg
          pd.pmset
          pd.nproc
          # top with the libutil.dylib its humanize_number comes from
          pd.top
          pd.libutilDylib
          # plutil and defaults on CoreFoundation and CFPreferences
          pd.plutil
          pd.defaults
          # PlistBuddy, scutil --get and caffeinate
          pd.plisttools
          pd.dtrace
          pd.libzDylib
        ]
      );
      # csr-active-config and the kernel's own fbt symbols, as the full images have, so dtrace sees every provider
      minimalBootArgs = "-v debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 gen9_debug=1 pdnouveau=1 csr-active-config=0x23 dtrace_kernel_symbol_mode=1";
      # the stripped base with the same commands and daemons as the desktop image, without what only a desktop session,
      # WSL or driver work uses
      baseSystemMinimal = pkgs.runCommand "puredarwin-basesystem-minimal-0.1" { meta.license = baseSystemLicences; } ''
        mkdir -p $out
        cp -a ${splitBaseSystemStripped}/. $out/
        chmod -R u+w $out
        cp -a ${pd.userlandNox}/. $out/
        chmod -R u+w $out
        rm $out/usr/libexec/{gui-session,wslinit} $out/bin/{mousemon,cpuctl,startx} $out/usr/sbin/drmprobe
      '';
      minimalPackages = [
        # wireless firmware, a machine without a cable has to get online to fetch anything else
        rtw89FirmwareBuild rtw88FirmwareBuild rtwnFirmwareBuild iwnFirmwareBuild runFirmwareBuild qwxFirmwareBuild brcmFirmwareBuild
        # the frameworks the daemons load, and the ones command line programs link
        pd.corefoundation pd.icu pd.libcxxabiDylib pd.libcxxDylib pd.libobjc pd.foundation
        (pd."framework-compat".override { textSystem = true; })
        pd.iokit pd.coreservices pd.security pd.symptomReporter pd.systemConfiguration pd.diskArbitration
        pd.libiconv pd.libzDylib pd.libutilDylib pd.localeData pd.tzdata
        pd.crashreporterd
        # the accounts: who the console logs in, and the passwords ssh, sudo and passwd check
        pd.libpdaccounts pd.accountTools
        # the shell and its tools
        pd.zsh pd.toybox pd.nano pd.less pd.top pd.ioreg pd.pmset pd.nproc pd.plutil pd.defaults pd.plisttools pd.dtrace
        # network and administration, image.nix writes sudoers and sets sudo's setuid bit
        pd.openssh pd.curl pd.sudo
        # disks
        pd.e2fsprogs
      ];
      # the smallest system people install: a text console, networking, ssh, sudo, disk tools, Nix and pd-update
      imageMinimalBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = baseSystemMinimal;
        extraPackages = minimalPackages;
        developerFiles = false;
        kc = kcBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        # BIOS through the MBR stages, 64-bit and 32-bit UEFI from the ESP, as image does
        inherit legacyBoot;
        extraLoaders = [ { loader = xnuLoaderIa32; efiBinary = "BOOTIA32.EFI"; } ];
        imageFileName = "puredarwin-minimal.img";
        espMB = 60;
        rootMB = 320;
        bootArgs = "debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 csr-active-config=0x23 dtrace_kernel_symbol_mode=1 pdnouveau=1";
      };
      # the text system for driver work: a verbose boot, the Swift, audio and Linux program support and the test
      # programs. The test images below are built on it
      imageDriverTestBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystemMinimal;
        extraPackages = strippedExtraPackages;
        kc = kcBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        # BIOS through the MBR stages, 64-bit and 32-bit UEFI from the ESP, as image does
        inherit legacyBoot;
        extraLoaders = [ { loader = xnuLoaderIa32; efiBinary = "BOOTIA32.EFI"; } ];
        imageFileName = "puredarwin-driver-test.img";
        espMB = 60;
        rootMB = 320;
        bootArgs = minimalBootArgs;
      };
      # image-driver-test with CoreGraphics and what it loads, for the CoreGraphics test run at boot
      imageCgTestBuild = imageDriverTestBuild.override {
        extraPackages = lib.unique (strippedExtraPackages ++ [
          pd.freetype2 pd.fontconfig pd.libpng pd.libjpeg pd.zlib pd.onyx2d pd.pdsurface
          pd.coregraphics pd."cg-ff-tests"
        ]);
        imageFileName = "puredarwin-cg-test.img";
        rootMB = 512;
      };
      # image-driver-test with the installer's disk tools and ssh, for testing them against a second disk
      imageToolsTestBuild = imageDriverTestBuild.override {
        extraPackages = strippedExtraPackages ++ [ pd.e2fsprogs pd.msdosCmds pd.pdbless pd.openssh ];
        imageFileName = "puredarwin-tools-test.img";
        rootMB = 512;
      };
      # image-tools-test with the media, audio and app frameworks and what they load, for the framework tests
      imageFrameworksTestBuild = imageDriverTestBuild.override {
        extraPackages = lib.unique (strippedExtraPackages ++ [
          pd.openssh pd.freetype2 pd.fontconfig pd.libpng pd.libjpeg pd.zlib pd.onyx2d pd.pdsurface
          pd.coregraphics pd.coretext pd.quartzcore pd.corevideo pd.applicationservices pd.openglFrameworkNox
          pd.mesaNox pd.gluNox llvmCrossBuild pd.llvmDrivers pd.pdVirglShim pd.wayland pd.appFrameworks pd.javascriptcore pd."frameworks-ff-tests"
          pd.fluidSoundfont
        ]);
        imageFileName = "puredarwin-frameworks-test.img";
        rootMB = 2048;
      };
      # image-driver-test with the example out-of-tree kext linked into an auxiliary KC
      imageAuxTestBuild = imageDriverTestBuild.override {
        kc = kcBuild.override { auxKexts = [ "PDAuxHello.kext" ]; };
        auxLoad = [ "org.puredarwin.example.AuxHello" ];
        imageFileName = "puredarwin-aux-test.img";
      };
      # image-driver-test with pd-rebuild-kc, whose build checks that the tool makes the image's own kernel
      imageRebuildKcTestBuild = imageDriverTestBuild.override (old: {
        extraPackages = old.extraPackages ++ [ kcToolsGuestBuild ];
        imageFileName = "puredarwin-rebuild-kc-test.img";
      });
      # image-driver-test under another name, kept for the pd-update tests that build it. Every image with a Nix has the
      # system tree in /nix/store now
      imageStoreMinimalBuild = imageDriverTestBuild.override {
        imageFileName = "puredarwin-store-minimal.img";
      };
      # BIOS boot through GRUB and xnu-loader's Multiboot2 ELF. UEFI still works
      grubMultibootBoot = xnu-loader.packages.${system}.kernel-grub-bios;
      # GRUB (BIOS and UEFI) loading xnu-loader through the Linux boot protocol,
      # with the kernel collection and boot-args in a cpio initrd
      imageGrubLinuxMinimalBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystemMinimal;
        extraPackages = strippedExtraPackages;
        kc = kcBuild;
        xnuLoader = xnuLoaderDefault;
        grubMultiboot = grubMultibootBoot;
        grubEfi = xnu-loader.packages.${system}.kernel-grub-efi;
        grubProtocol = "linux";
        apfsprogs = pkgs.apfsprogs;
        imageFileName = "puredarwin-grub-linux-minimal.img";
        espMB = 60;
        rootMB = 260;
        bootArgs = minimalBootArgs;
      };
      # ps from PureDarwin's own userland, toybox's ps reads Linux /proc
      psOnlyBuild = pkgs.runCommand "puredarwin-ps" { meta.license = lib.licenses.bsd3; } ''
        mkdir -p $out/bin
        cp "$(find ${pd.userlandNox} -path '*/bin/ps' | head -n 1)" $out/bin/ps
      '';
      # the kernel log, the wifi tool with its autojoin job and the power daemon, for bringing drivers up in the minimal image
      diagToolsBuild = pkgs.runCommand "puredarwin-diag-tools" { meta.license = with lib.licenses; [ bsd3 apsl20 mpl20 bsd2 ]; } ''
        mkdir -p $out/bin $out/usr/sbin $out/System/Library/LaunchDaemons
        cp "$(find ${pd.userlandNox} -path '*/bin/dmesg' | head -n 1)" $out/bin/dmesg
        cp "$(find ${pd.userlandNox} -path '*/usr/sbin/wifiutil' | head -n 1)" $out/usr/sbin/wifiutil
        cp "$(find ${pd.userlandNox} -path '*/usr/sbin/pdpowerd' | head -n 1)" $out/usr/sbin/pdpowerd
        mkdir -p $out/usr/libexec
        cp "$(find ${pd.userlandNox} -path '*/usr/libexec/pd-dmesg-save' | head -n 1)" $out/usr/libexec/pd-dmesg-save
        cp "$(find ${pd.userlandNox} -name org.puredarwin.pdpowerd.plist | head -n 1)" $out/System/Library/LaunchDaemons/
        # the AppleDouble parser the kernel asks for xattrs on filesystems without native ones
        cp "$(find ${pd.userlandNox} -path '*/usr/libexec/doubleagentd' | head -n 1)" $out/usr/libexec/doubleagentd
        cp "$(find ${pd.userlandNox} -name com.apple.doubleagentd.plist | head -n 1)" $out/System/Library/LaunchDaemons/
        # joins a remembered network at boot
        cp "$(find ${pd.userlandNox} -name org.puredarwin.wifi-autojoin.plist | head -n 1)" $out/System/Library/LaunchDaemons/
        # DHCP for wired interfaces that appear after boot
        cp "$(find ${pd.userlandNox} -path '*/usr/libexec/pd-net-hotplug' | head -n 1)" $out/usr/libexec/pd-net-hotplug
        mkdir -p $out/sbin
        cp "$(find ${pd.userlandNox} -path '*/sbin/ifconfig' | head -n 1)" $out/sbin/ifconfig
        cp "$(find ${pd.userlandNox} -name org.puredarwin.net-hotplug.plist | head -n 1)" $out/System/Library/LaunchDaemons/
      '';
      # the stripped base has zsh but no /bin/sh, which the session script and launchd jobs run under
      binShBuild = pkgs.runCommand "puredarwin-bin-sh" { meta.license = pkgs.zsh.meta.license; } ''
        mkdir -p $out/bin
        ln -s zsh $out/bin/sh
      '';
      # the Wayland counterpart of a minimal X11 session: neuswc with pdwm, and the
      # desktop started by org.puredarwin.argon.
      # pdkext alone from the userland, it loads the aux KC at boot for PDFBSDix and the drm kexts
      pdkextFiles = pkgs.runCommand "puredarwin-pdkext" { meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ]; } ''
        mkdir -p $out/usr/sbin $out/System/Library/LaunchDaemons
        cp ${pd.userland}/usr/sbin/pdkext $out/usr/sbin/pdkext
        cp ${pd.userland}/System/Library/LaunchDaemons/org.puredarwin.pdkext.plist $out/System/Library/LaunchDaemons/
      '';
      # chown and sysctl from the userland, activation sets owners with one and the other tells which generation booted
      # reboot and shutdown are what an update, the login window and the installer restart with
      updateCommandFiles = pkgs.runCommand "puredarwin-update-commands" { } ''
        mkdir -p $out/bin
        for c in chown sysctl reboot shutdown halt poweroff; do cp "$(find ${pd.userlandNox} -path "*/bin/$c" | head -n 1)" $out/bin/$c; done
      '';
      imageWaylandMinimalBuild = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystemStripped;
        extraPackages = lib.unique (strippedExtraPackages ++ waylandDesktopPackages ++ [ binShBuild ]
          ++ gpuDefaultPackages ++ [ pdkextFiles updateCommandFiles ]);
        kc = kcGpuBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        imageFileName = "puredarwin-wayland-minimal.img";
        espMB = 60;
        rootMB = 1200;
        # a graphical boot: the progress bar instead of the verbose log, which -v brings back
        # csr-active-config=0x23 lets the unprotected aux KC load (0x3) and opens DTrace up to fbt/sdt (0x20),
        # dtrace_kernel_symbol_mode=1 has the kernel give fbt its own symbols, no CoreSymbolication needed
        bootArgs = "debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopprogress=1 csr-active-config=0x23 dtrace_kernel_symbol_mode=1 pdnouveau=1";
      };
      # the stripped base system carries no userland, so the commands pdinstall runs come from it here
      installerCommands = pkgs.runCommand "puredarwin-installer-commands" { } ''
        mkdir -p $out/sbin $out/usr/sbin
        cp "$(find ${pd.userlandNox} -path '*/sbin/pdinstall' | head -n 1)" $out/sbin/pdinstall
        cp "$(find ${pd.userlandNox} -path '*/sbin/gpt' | head -n 1)" $out/usr/sbin/gpt
        mkdir -p $out/bin
        for c in mount umount; do cp "$(find ${pd.userlandNox} -path "*/sbin/$c" | head -n 1)" $out/sbin/$c; done
        # minimal and wayland images have tee, toybox is built without it
        for c in sync mktemp tee; do cp "$(find ${pd.userlandNox} -path "*/bin/$c" | head -n 1)" $out/bin/$c; done
        # pdinstall finds the disk it runs from with BSD stat flags, toybox's stat has none
        cp "$(find ${pd.userlandNox} -path '*/bin/stat' | head -n 1)" $out/bin/stat
      '';
      # the console is root's and the session opens Install PureDarwin on a drive that has this file, pdinstall leaves
      # it behind
      installMediaMarker = pkgs.runCommand "puredarwin-install-media-marker" { } "mkdir -p $out; echo 1 > $out/.pd-install-media";
      # the text install drive: image-minimal with the disk and network tools and a root shell that says how to install
      imageInstallerCliBuild = imageMinimalBuild.override {
        extraPackages = minimalPackages ++ [ updateCommandFiles
          installerCommands installMediaMarker pd.pdupgrade
          # its ssh server lets nobody in, no account has a password until one is set
          (pkgs.runCommand "puredarwin-installer-cli-files" { } "install -Dm444 ${./image/installer-howto.txt} $out/usr/share/pdinstall/howto")
        ];
        imageFileName = "puredarwin-installer-cli.img";
        rootMB = 320;
        spareGeneration = false;
        updateFlavour = "minimal";
      };
      # the install and rescue drive: the desktop with the disk tools, pdinstall and Install PureDarwin
      imageInstallerBuild = imageWaylandMinimalBuild.override (old: {
        extraPackages = old.extraPackages ++ [ pd.e2fsprogs pd.msdosCmds pd.pdbless pd.installer
          installerCommands installMediaMarker pd.pdupgrade
        ];
        imageFileName = "puredarwin-installer.img";
        # the root is sized to what is on it, the installed system gets its room from the disk it goes to
        rootMB = 1024;
        spareGeneration = false;
        updateFlavour = "wayland";
        bootFilesInTree = true;
      });
      # the same system as the install drive, run from a ramdisk so it works from a CD
      installerRamdiskBuild = imageInstallerBuild.override (old: {
        netbootOnly = true;
        useRamdisk = true;
        # pdinstall copies the live system to the disk, so what it installs gets the store layout and pd-update
        nixStore = true;
        # the tree is about 1200 MB, the rest is what the live system can write
        ramdiskMB = 1536;
        bootArgs = old.bootArgs + " rd=md0";
      });
      # a hybrid ISO: the ESP (loader, kernel, ramdisk) is a file inside the ISO that El Torito boots from a CD,
      # and a GPT entry points at the same file for a USB stick written with dd. inside the ISO volume, because
      # firmware sizes an El Torito image too big for its 16 bit count by where the volume ends
      isoInstallerBuild = pkgs.runCommand "puredarwin-installer-iso" {
        nativeBuildInputs = [ pkgs.dosfstools pkgs.mtools pkgs.xorriso ];
      } ''
        n=${installerRamdiskBuild}
        mkdir -p iso/boot
        # the ESP holds the ramdisk whole, sized to its files plus room for the FAT itself
        kb=$(( ( $(stat -c %s $n/ramdisk.img) + $(stat -c %s $n/kernel) + $(stat -c %s $n/BOOTX64.EFI) ) / 1024 + 16384 ))
        mkfs.vfat -F 32 -n PUREDARWIN -C iso/boot/efi.img $kb >/dev/null
        mmd -i iso/boot/efi.img ::/EFI ::/EFI/BOOT
        mcopy -i iso/boot/efi.img $n/BOOTX64.EFI $n/kernel $n/boot-args.txt ::/EFI/BOOT/
        mcopy -i iso/boot/efi.img $n/ramdisk.img ::/ramdisk.img
        echo "PureDarwin installer, boot it in UEFI mode" > iso/README.TXT
        mkdir -p $out
        xorriso -as mkisofs -o $out/puredarwin-installer.iso -iso-level 3 -V PUREDARWIN -R -J \
          -e boot/efi.img -no-emul-boot -isohybrid-gpt-basdat \
          iso
      '';
      # One body for every UEFI runner. The differences between them are real
      # but small - firmware, accelerator, CPU, how the disk is attached - so
      # they are parameters rather than four near-copies that drift apart.
      # One body for every UEFI runner. The differences between them are real
      # but small - firmware, accelerator, CPU, how the disk is attached - so
      # they are parameters rather than several near-copies that drift apart.
      #
      # The qemu invocation is assembled as an array rather than a
      # backslash-continued command: an option that contributes no arguments
      # would otherwise leave a blank line mid-continuation, which ends the
      # command early and makes the next flag look like a command name.
      # Zero-initialize H.264 VA-API param structs in virglrenderer (uninitialized stack caused vaEndPicture 0x1)
      virglrendererVideo = pkgs.virglrenderer.overrideAttrs (old: {
        postPatch = (old.postPatch or "") + ''
          substituteInPlace src/vrend/virgl_video.c \
            --replace-fail "VAPictureParameterBufferH264 pic_param;" "VAPictureParameterBufferH264 pic_param = {0};" \
            --replace-fail "VAIQMatrixBufferH264 iq_matrix;" "VAIQMatrixBufferH264 iq_matrix = {0};" \
            --replace-fail "VASliceParameterBufferH264 slice_param;" "VASliceParameterBufferH264 slice_param = {0};" \
            --replace-fail "//vapp->picture_width_in_mbs_minus1  = (codec->width - 1) / 16;" "vapp->picture_width_in_mbs_minus1  = (codec->width - 1) / 16;" \
            --replace-fail "//vapp->picture_height_in_mbs_minus1 = (codec->height - 1) / 16;" "vapp->picture_height_in_mbs_minus1 = (codec->height - 1) / 16;" \
            --replace-fail "//vasp->slice_type;" "vasp->slice_type = (desc->num_ref_frames == 0) ? 2 : 0;"
          substituteInPlace src/vrend/virgl_video.c \
            --replace-fail "va_stat = vaCreateSurfaces(va_dpy, format," "uint64_t pd_linear_mod = DRM_FORMAT_MOD_LINEAR; VADRMFormatModifierList pd_mod_list = { 1, &pd_linear_mod }; VASurfaceAttrib pd_attrib = { VASurfaceAttribDRMFormatModifiers, VA_SURFACE_ATTRIB_SETTABLE, { VAGenericValueTypePointer, { .p = &pd_mod_list } } }; va_stat = vaCreateSurfaces(va_dpy, format," \
            --replace-fail "args->width, args->height, &sfc, 1, NULL, 0);" "args->width, args->height, &sfc, 1, &pd_attrib, 1); if (VA_STATUS_SUCCESS != va_stat) va_stat = vaCreateSurfaces(va_dpy, format, args->width, args->height, &sfc, 1, NULL, 0);"
        '';
      });

      # Enable virglrenderer's VA-API video decode forwarding in virtio-gpu-gl
      qemuVirglVideo = if pkgs.stdenv.isLinux then (pkgs.qemu_kvm.override { virglrenderer = virglrendererVideo; }).overrideAttrs (old: {
        postPatch = (old.postPatch or "") + ''
          substituteInPlace hw/display/virtio-gpu-virgl.c \
            --replace-fail "static struct virgl_renderer_callbacks virtio_gpu_3d_cbs = {" \
                           "static int pd_virgl_get_drm_fd(void *opaque) {
              const char *node = getenv(\"PUREDARWIN_VM_RENDERNODE\");
              return open(node && node[0] ? node : \"/dev/dri/renderD128\", O_RDWR | O_CLOEXEC);
          }

          static struct virgl_renderer_callbacks virtio_gpu_3d_cbs = {" \
            --replace-fail "ret = virgl_renderer_init(g, flags, &virtio_gpu_3d_cbs);" \
                           "if (virtio_gpu_3d_cbs.get_drm_fd == NULL)
              virtio_gpu_3d_cbs.get_drm_fd = pd_virgl_get_drm_fd;
          flags |= (1u << 11); /* VIRGL_RENDERER_USE_VIDEO */
          ret = virgl_renderer_init(g, flags, &virtio_gpu_3d_cbs);"
        '';
      }) else pkgs.qemu;

      mkRunner =
        { name
        , imageNames            # candidates looked for in $PWD and result/
        , imageHint             # the flake target named in the "no image" error
        , firmware ? x86Pkgs.OVMF.fd   # null: must be supplied via the environment
        , machine
        , cpuVar ? "PUREDARWIN_VM_CPU"
        , cpuDefault
        , smpDefault ? "4"
        , diskStyle ? "simple"  # "simple" | "switch" (ahci/virtio via env)
        , network ? false
        , audio ? true
        , pciMmio64 ? true      # OVMF's 64-bit MMIO window; X64 firmware only
        , noReboot ? true
        }:
        let
          # One shell token per element, each emitted already quoted: an
          # unquoted element containing a comma reads as an attempt to separate
          # array elements, and a flag and its value must stay separate argv
          # entries. Values needing expansion carry their own "${...}".
          q = tok: ''"${tok}"'';
          qemuArgs =
            [
              (q "-machine") (q machine)
              (q "-cpu") ''"''${${cpuVar}:-${cpuDefault}}"''
              (q "-smp") ''"''${PUREDARWIN_VM_SMP:-${smpDefault}}"''
              (q "-m") ''"''${PUREDARWIN_VM_MEMORY:-4096}"''
              (q "-vga") ''"''${PUREDARWIN_VM_VGA:-std}"''
            ]
            ++ lib.optionals pciMmio64 [
              # PUREDARWIN_VM_MMIO64_MB=33554432 puts the 64-bit BARs above 16 TiB, as some firmware does
              (q "-fw_cfg") ''"name=opt/ovmf/X-PciMmio64Mb,string=''${PUREDARWIN_VM_MMIO64_MB:-2048}"''
            ]
            ++ [
              (q "-drive") ''"if=pflash,format=raw,unit=0,readonly=on,file=$ovmf_code"''
              (q "-drive") ''"if=pflash,format=raw,unit=1,file=$ovmf_vars"''
            ]
            ++ lib.optionals network [
              (q "-device") (q "virtio-net,netdev=net0")
              # the guest's ssh on the host, PUREDARWIN_VM_SSH_PORT picks another port for a second VM
              (q "-netdev") ''"user,id=net0,hostfwd=tcp::''${PUREDARWIN_VM_SSH_PORT:-2222}-:22"''
            ]
            ++ [
              (q "-device") (q "qemu-xhci,id=xhci")
              (q "-device") (q "usb-kbd,bus=xhci.0")
              # a mouse, which QEMU locks to its window after a click so games can turn the view, Ctrl+Alt+G lets go.
              # neuswc draws its pointer itself. PUREDARWIN_VM_MOUSE=virtio-tablet-pci never locks it
              (q "-device") ''"''${PUREDARWIN_VM_MOUSE:-virtio-mouse-pci}"''
            ]
            ++ lib.optionals audio [
              (q "-device") (q "intel-hda,id=hda")
              (q "-device") (q "hda-duplex,audiodev=snd0")
              (q "-audiodev") ''"''${PUREDARWIN_VM_AUDIODEV:-none},id=snd0"''
            ]
            ++ [ (q "-serial") (q "mon:stdio") ]
            ++ lib.optionals noReboot [ (q "-no-reboot") (q "-no-shutdown") ];
        in
        pkgs.writeShellApplication {
          inherit name;
          runtimeInputs = [ qemuVirglVideo ];
          text = ''
            set -euo pipefail

            ${lib.optionalString (lib.hasInfix "accel=kvm" machine) ''
            if [ "$(uname -m)" != x86_64 ]; then
              echo "${name}: KVM runs x86 systems only on an x86 machine. .#kvm runs the arm64 image on arm64," >&2
              echo "  .#vm emulates an x86 machine, which is slow" >&2
              exit 1
            fi
            ''}
            state_dir="''${PUREDARWIN_VM_STATE_DIR:-$PWD/.${name}}"
            image="''${PUREDARWIN_IMAGE:-}"
            ${if firmware == null then ''
            # No firmware is built for this configuration; see the comment on
            # the runner that sets firmware = null.
            ovmf_code="''${PUREDARWIN_OVMF_CODE:-}"
            ovmf_vars_template="''${PUREDARWIN_OVMF_VARS_TEMPLATE:-}"
            if [ -z "$ovmf_code" ] || [ -z "$ovmf_vars_template" ]; then
              echo "${name}: set PUREDARWIN_OVMF_CODE and PUREDARWIN_OVMF_VARS_TEMPLATE to a 32-bit (IA32) UEFI firmware." >&2
              echo "  There is no IA32 OVMF to default to: edk2 202602 ships only OvmfPkgX64.dsc," >&2
              echo "  OvmfPkgIa32X64.dsc (32-bit PEI but 64-bit DXE, so it loads BOOTX64.EFI, not" >&2
              echo "  BOOTIA32.EFI) and OvmfXen.dsc - upstream dropped the pure-IA32 platform." >&2
              echo "  Use an IA32 build from an older edk2 (OvmfPkgIa32.dsc existed through ~2024)," >&2
              echo "  a distro package, or a dump of the target machine's own firmware." >&2
              exit 1
            fi
            '' else ''
            ovmf_code="''${PUREDARWIN_OVMF_CODE:-${firmware}/FV/OVMF_CODE.fd}"
            ovmf_vars_template="''${PUREDARWIN_OVMF_VARS_TEMPLATE:-${firmware}/FV/OVMF_VARS.fd}"
            ''}
            ovmf_vars="''${PUREDARWIN_OVMF_VARS:-$state_dir/OVMF_VARS.fd}"

            if [ -z "$image" ]; then
              for candidate in ${lib.concatMapStringsSep " " (n: ''"$PWD/${n}" "$PWD/result/${n}"'') imageNames}; do
                if [ -e "$candidate" ]; then
                  image="$candidate"
                  break
                fi
              done
            fi
            if [ -z "$image" ]; then
              echo "${name}: no image found, set PUREDARWIN_IMAGE or run nix build ${imageHint}" >&2
              exit 1
            fi

            image_readonly_opt=""
            if [ ! -w "$image" ]; then
              image_readonly_opt=",snapshot=on"
            fi

            mkdir -p "$state_dir"
            if [ ! -e "$ovmf_vars" ]; then
              cp "$ovmf_vars_template" "$ovmf_vars"
              chmod u+w "$ovmf_vars"
            fi

            # PUREDARWIN_VM_VENUS=1 renders a venus/blob virtio-gpu on the host GPU, and virtio disks move to an iothread
            # so host shader compiles in the render worker don't stall guest I/O into IOStorageFamily timeouts.
            venus_args=()
            disk_iothread=""
            if [ -n "''${PUREDARWIN_VM_VENUS:-}" ]; then
              # virglrenderer dlopens libvulkan.so, the ICDs come from the host driver
              export LD_LIBRARY_PATH="${pkgs.vulkan-loader}/lib''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
              venus_args=(
                -vga none
                -device "virtio-gpu-gl-pci,venus=on,blob=on,hostmem=''${PUREDARWIN_VM_HOSTMEM:-1G}"
                -display "''${PUREDARWIN_VM_DISPLAY:-egl-headless,rendernode=''${PUREDARWIN_VM_RENDERNODE:-/dev/dri/renderD128}}"
                -object "iothread,id=io0"
              )
              disk_iothread=",iothread=io0"
            fi
            # PUREDARWIN_VM_DISPLAY outside venus too, e.g. none for a headless run
            display_args=()
            if [ -z "''${PUREDARWIN_VM_VENUS:-}" ] && [ -n "''${PUREDARWIN_VM_DISPLAY:-}" ]; then
              display_args=(-display "$PUREDARWIN_VM_DISPLAY")
            fi

            ${if diskStyle == "switch" then ''
            case "''${PUREDARWIN_VM_DISK:-ahci}" in
              virtio|virtio-blk)
                disk_args=(
                  -drive "if=none,id=system,file=$image,format=raw,cache=writeback$image_readonly_opt"
                  -device "virtio-blk-pci,drive=system$disk_iothread"
                )
                ;;
              ahci)
                disk_args=(
                  -device "ich9-ahci,id=sata"
                  -drive "if=none,id=system,file=$image,format=raw,cache=writeback$image_readonly_opt"
                  -device "ide-hd,bus=sata.0,drive=system"
                )
                ;;
              *)
                echo "PUREDARWIN_VM_DISK must be 'ahci' or 'virtio'" >&2
                exit 1
                ;;
            esac
            '' else ''
            disk_args=(-drive "id=root,format=raw,file=$image$image_readonly_opt")
            ''}

            qemu_args=(
              ${lib.concatStringsSep "\n              " qemuArgs}
            )
            qemu_args+=("''${disk_args[@]}")
            qemu_args+=("''${venus_args[@]}")
            qemu_args+=("''${display_args[@]}")

            # Zero-or-one argument, so it cannot be an array element: an unset
            # variable would contribute an empty argv entry.
            if [ -n "''${PUREDARWIN_VM_NETDUMP:-}" ]; then
              qemu_args+=(-object "filter-dump,id=netdump,netdev=net0,file=$PUREDARWIN_VM_NETDUMP")
            fi

            # GL and Vulkan drivers from this flake's mesa, the host's /run/opengl-driver may need a newer glibc
            # than this qemu has. PUREDARWIN_VM_SYSTEMGL=1 keeps the host's drivers
            if [ -z "''${PUREDARWIN_VM_SYSTEMGL:-}" ]; then
              export __EGL_VENDOR_LIBRARY_DIRS="${pkgs.mesa}/share/glvnd/egl_vendor.d"
              export LIBGL_DRIVERS_PATH="${pkgs.mesa}/lib/dri"
              export LIBVA_DRIVERS_PATH="${pkgs.mesa}/lib/dri"
              export GBM_BACKENDS_PATH="${pkgs.mesa}/lib/gbm"
              export __GLX_VENDOR_LIBRARY_NAME=mesa
              export VK_DRIVER_FILES="${pkgs.mesa}/share/vulkan/icd.d/radeon_icd.x86_64.json:${pkgs.mesa}/share/vulkan/icd.d/intel_icd.x86_64.json:${pkgs.mesa}/share/vulkan/icd.d/nouveau_icd.x86_64.json"
              export LD_LIBRARY_PATH="${pkgs.mesa}/lib:${pkgs.libglvnd}/lib''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
            fi

            exec "''${PUREDARWIN_VM_QEMU:-qemu-system-x86_64}" "''${qemu_args[@]}" "$@"
          '';
        };

      mkUefiRunner = args: mkRunner ({
        # the first one found wins: the full desktop image, then the minimal and wayland ones from their nix build
        imageNames = [ "puredarwin.img" "puredarwin-minimal.img" "puredarwin-driver-test.img" "puredarwin-wayland.img" "puredarwin-wayland-minimal.img"
          "puredarwin-wayland-dev.img" ];
        imageHint = ".#image";
        diskStyle = "switch";
        network = true;
        # As this runner has always behaved: a reboot inside the guest
        # restarts it rather than stopping the machine.
        noReboot = false;
      } // args);

      runVm = mkUefiRunner {
        name = "puredarwin-vm";
        machine = "q35";
        cpuDefault = "IvyBridge,vendor=GenuineIntel";
      };

      runKvm = mkUefiRunner {
        name = "puredarwin-kvm";
        machine = "q35,accel=kvm";
        cpuVar = "PUREDARWIN_KVM_CPU";
        # PUREDARWIN_VM_CPU too, the name the other settings use, PUREDARWIN_KVM_CPU wins when both are set
        cpuDefault = "\${PUREDARWIN_VM_CPU:-host}";
      };

      # app compatibility: fetch the apps in tools/compat/apps.json, check their imports, run each in the desktop image
      # the pdlinux backend runs when --pdlinux and --pdlinux-root are given, pdlinux is a flake of its own
      compatTools = with pkgs; [ python3 qemu_kvm llvmPackages_21.bintools-unwrapped _7zz p7zip unzip cpio curl gnutar gzip mtools
        git xorg-server xwd xwininfo imagemagick ];
      runAppCompat = pkgs.writeShellApplication {
        name = "puredarwin-app-compat";
        runtimeInputs = compatTools;
        text = ''
          export OVMF_FD=${x86Pkgs.OVMF.fd}/FV
          exec python3 ${../tools/compat}/compat.py --image ${imageWaylandBuild} --systree ${imageWaylandBuild.systemTree} "$@"
        '';
      };

      # every GUI app on an image, one at a time: appsweep IMAGE OUTDIR [--size WxH] [--baseline DIR] [--grid 9|12],
      # frames, labelled collages and report.md/report.json with what looks wrong (see tools/appsweep/appsweep.py)
      appSweep = pkgs.writeShellApplication {
        name = "appsweep";
        runtimeInputs = with pkgs; [ (python3.withPackages (p: [ p.pillow ])) qemu_kvm mtools coreutils gnutar ];
        text = ''
          export OVMF_FD=${x86Pkgs.OVMF.fd}/FV
          export APPSWEEP_FONT=${pkgs.dejavu_fonts}/share/fonts/truetype/DejaVuSans.ttf
          export PD_COMPAT_DIR=${../tools/compat}
          exec python3 ${../tools/appsweep}/appsweep.py "$@"
        '';
      };

      # the whole suite for CI: compat-ci DB OUT [compat.py args]. Adds this run to the database DB, refreshes the
      # framework inventory and writes the static site to OUT. PDLINUX (a pdlinux build) runs the pdlinux backend too,
      # on PDLINUX_ROOT or the pdlinux system tree, and PD_COMMIT/PDLINUX_COMMIT name the revisions tested
      runCompatCi = pkgs.writeShellApplication {
        name = "puredarwin-compat-ci";
        runtimeInputs = compatTools;
        text = ''
          db=''${1:?usage: compat-ci DB OUT [compat.py args]}
          out=''${2:?usage: compat-ci DB OUT [compat.py args]}
          shift 2
          export OVMF_FD=${x86Pkgs.OVMF.fd}/FV
          mkdir -p "$db"
          extra=()
          if [ -n "''${PDLINUX:-}" ]; then
            extra+=(--pdlinux "$PDLINUX" --pdlinux-root "''${PDLINUX_ROOT:-${pdlinuxTreeFull}}")
          fi
          rc=0
          python3 ${../tools/compat}/compat.py --image ${imageWaylandBuild} --systree ${imageWaylandBuild.systemTree} \
            --db "$db" "''${extra[@]}" "$@" || rc=$?
          python3 ${../tools/compat}/inventory.py --sdk ${pkgs.apple-sdk_26.src} --root ${imageWaylandBuild.systemTree} \
            --json "$db/inventory.json" > "$db/framework-inventory.md"
          # DOCS_URL makes the header links absolute, for a site hosted away from the docs (cdn.lab004.dev/compat/)
          docs=()
          if [ -n "''${DOCS_URL:-}" ]; then
            docs+=(--docs-url "$DOCS_URL")
          fi
          python3 ${../tools/compat}/site.py --db "$db" --out "$out" "''${docs[@]}"
          # 1 means a regression against the last run, the site is still written
          exit "$rc"
        '';
      };

      # Xcode from its .xip to a launch in pdlinux, with no hand-holding: xcode-acceptance XIP OUT [args], writes
      # OUT/report.md with the furthest stage reached and which environment workarounds are still needed.
      # PDLINUX_SHELL names the pdlinux-shell runner (pdlinux is a flake of its own), see tools/xcode-acceptance
      runXcodeAcceptance = pkgs.writeShellApplication {
        name = "xcode-acceptance";
        runtimeInputs = with pkgs; [ python3 xorg-server xwininfo imagemagick time coreutils ];
        text = ''
          export PD_ACCEPTANCE_TREE=''${PD_ACCEPTANCE_TREE:-${pdlinuxTreeFull}}
          exec python3 ${../tools/xcode-acceptance}/xcode-acceptance.py "$@"
        '';
      };

      # the arm64 desktop tree for pdlinux on an arm64 Linux host, without the Windows compatibility layer and its
      # mingw compilers, which pdlinux does not use, and without Ladybird, as the x86_64 tree has none
      arm64DesktopTree = (imageArm64VirtWaylandBuild.override {
        baseSystem = splitBaseSystemArm64VirtUserland;
        extraPackages = lib.filter (p: !(lib.any (n: lib.hasInfix n (lib.getName p)) [ "wine" "dxvk" "mingw" "cabextract" "fex" "kc-tools-guest" "ladybird" ]))
          imageExtraPackagesArm64Nox;
      }).systemTree;
      # the pdlinux root with the GPU Mesa built for X11 as well as Wayland: its Vulkan and GL carry the xcb and xlib
      # window system platforms, with the loader and the X libraries they link, ahead of the Wayland-only tree
      mesaGpuX11 = pd.mesaBuild.override {
        withAmdgpuDrm = true;
        libdrmAmdgpu = pd.libdrmAmdgpu;
        libelf = pd.libelf;
        withIntelDrm = true;
        withNouveauDrm = true;
        withVirgl = true;
        virglDrm = true;
        mesaClcTools = pkgs.mesa.cross_tools;
      };
      vulkanLoaderX11 = pd.vulkanLoader.override { wayland = pd.wayland; };

      # 32-bit UEFI firmware. edk2 removed OvmfPkgIa32.dsc in stable202511, so
      # the sources are pinned to stable202508 - the last release that has it.
      # OvmfPkgIa32X64.dsc is not a substitute: its DXE phase is 64-bit, so it
      # loads BOOTX64.EFI rather than the BOOTIA32.EFI an ia32 image ships.
      edk2Ia32 = pkgs.pkgsi686Linux.edk2.overrideAttrs (old: {
        version = "202508";
        src = pkgs.fetchFromGitHub {
          owner = "tianocore";
          repo = "edk2";
          rev = "edk2-stable202508";
          fetchSubmodules = true;
          hash = "sha256-YZcjPGPkUQ9CeJS9JxdHBmpdHsAj7T0ifSZWZKyNPMk=";
        };
      });

      ovmfIa32 = (pkgs.pkgsi686Linux.OVMF.override {
        edk2 = edk2Ia32;
        projectDscPath = "OvmfPkg/OvmfPkgIa32.dsc";
        fwPrefix = "OVMF";
        metaPlatforms = [ "i686-linux" "x86_64-linux" ];
      });

      # ia32 differs in exactly two things: the firmware is 32-bit, and OVMF's
      # 64-bit MMIO window does not exist there.
      mkIa32Runner = args: mkUefiRunner ({
        imageNames = [ "puredarwin-ia32-minimal.img" "puredarwin-ia32.img" ];
        imageHint = ".#image-ia32-minimal";
        firmware = ovmfIa32.fd;
        pciMmio64 = false;
      } // args);

      runVmIa32 = mkIa32Runner {
        name = "puredarwin-vm-ia32";
        machine = "q35";
        cpuDefault = "Penryn";
      };

      runKvmIa32 = mkIa32Runner {
        name = "puredarwin-kvm-ia32";
        machine = "q35,accel=kvm";
        cpuVar = "PUREDARWIN_KVM_CPU";
        # PUREDARWIN_VM_CPU too, the name the other settings use, PUREDARWIN_KVM_CPU wins when both are set
        cpuDefault = "\${PUREDARWIN_VM_CPU:-host}";
      };

      runVmLegacy = pkgs.writeShellApplication {
        name = "puredarwin-vm-legacy";
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          image="''${PUREDARWIN_IMAGE:-}"
          if [ -z "$image" ]; then
            if [ -e "$PWD/puredarwin-legacy.img" ]; then
              image="$PWD/puredarwin-legacy.img"
            elif [ -e "$PWD/result/puredarwin-legacy.img" ]; then
              image="$PWD/result/puredarwin-legacy.img"
            else
              echo "puredarwin-vm-legacy: no image found, set PUREDARWIN_IMAGE or run nix build .#image-legacy" >&2
              exit 1
            fi
          fi

          image_readonly_opt=""
          if [ ! -w "$image" ]; then
            image_readonly_opt=",snapshot=on"
          fi

          exec qemu-system-x86_64 \
            -machine q35 \
            -cpu "''${PUREDARWIN_VM_CPU:-Penryn}" \
            -m "''${PUREDARWIN_VM_MEMORY:-4096}" \
            -smp "''${PUREDARWIN_VM_SMP:-1}" \
            -vga "''${PUREDARWIN_VM_VGA:-std}" \
            -device piix3-ide,id=legacy-ide \
            -drive "if=none,id=system,file=$image,format=raw$image_readonly_opt" \
            -device ide-hd,bus=legacy-ide.0,drive=system \
            -device qemu-xhci,id=xhci \
            -device usb-kbd,bus=xhci.0 \
            -device usb-mouse,bus=xhci.0 \
            -device intel-hda,id=hda \
            -device hda-duplex,audiodev=snd0 \
            -audiodev "''${PUREDARWIN_VM_AUDIODEV:-none},id=snd0" \
            -serial mon:stdio \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      runKvmLegacy = pkgs.writeShellApplication {
        name = "puredarwin-kvm-legacy";
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          image="''${PUREDARWIN_IMAGE:-}"
          if [ -z "$image" ]; then
            if [ -e "$PWD/puredarwin-legacy.img" ]; then
              image="$PWD/puredarwin-legacy.img"
            elif [ -e "$PWD/result/puredarwin-legacy.img" ]; then
              image="$PWD/result/puredarwin-legacy.img"
            else
              echo "puredarwin-kvm-legacy: no image found, set PUREDARWIN_IMAGE or run nix build .#image-legacy" >&2
              exit 1
            fi
          fi

          image_readonly_opt=""
          if [ ! -w "$image" ]; then
            image_readonly_opt=",snapshot=on"
          fi

          exec qemu-system-x86_64 \
            -machine q35,accel=kvm \
            -cpu "''${PUREDARWIN_KVM_CPU:-host}" \
            -m "''${PUREDARWIN_VM_MEMORY:-4096}" \
            -smp "''${PUREDARWIN_VM_SMP:-1}" \
            -vga "''${PUREDARWIN_VM_VGA:-std}" \
            -device piix3-ide,id=legacy-ide \
            -drive "if=none,id=system,file=$image,format=raw,cache=writeback$image_readonly_opt" \
            -device ide-hd,bus=legacy-ide.0,drive=system \
            -device virtio-net,netdev=net0 \
            -netdev user,id=net0,hostfwd=tcp::2222-:22 \
            ''${PUREDARWIN_VM_NETDUMP:+-object filter-dump,id=netdump,netdev=net0,file="$PUREDARWIN_VM_NETDUMP"} \
            -device qemu-xhci,id=xhci \
            -device usb-kbd,bus=xhci.0 \
            -device usb-mouse,bus=xhci.0 \
            -device intel-hda,id=hda \
            -device hda-duplex,audiodev=snd0 \
            -audiodev "''${PUREDARWIN_VM_AUDIODEV:-none},id=snd0" \
            -serial mon:stdio \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      # xnu-loader as a Linux bzImage: QEMU -kernel loads it, and the initrd is a
      # cpio of the minimal image's kernel collection and boot-args
      kernelBootMinimal = pkgs.runCommand "puredarwin-kernel-boot-minimal" {
        nativeBuildInputs = [ pkgs.cpio ];
      } ''
        mkdir -p root/EFI/BOOT $out
        cp ${kcBuild}/kernel root/EFI/BOOT/kernel
        printf '%s' ${lib.escapeShellArg minimalBootArgs} > root/EFI/BOOT/boot-args.txt
        (cd root && find EFI | sort | cpio -o -H newc --reproducible --quiet) > $out/initrd.cpio
        cp ${xnu-loader.packages.${system}.kernel-multiboot2}/boot/xnu-loader.bzImage $out/
      '';
      wslBootArgs = "keepsyms=1 rd=md0 pd_pivot_root=1";
      wslDebugBootArgs = "-v keepsyms=1 serial=3 rd=md0 pd_pivot_root=1";
      wslImage = pkgs.callPackage ../image.nix {
        systemNix = imageExtraPackageSet.nix;
        updateTools = [ pd.pdbless pd.pdUpdateHelper pd.msdosCmds ];
        baseSystem = splitBaseSystemMinimal;
        extraPackages = strippedExtraPackages;
        kc = kcBuild;
        xnuLoader = xnuLoaderDefault;
        apfsprogs = pkgs.apfsprogs;
        imageFileName = "puredarwin-wsl-root.img";
        espMB = 60;
        rootMB = 260;
        bootArgs = minimalBootArgs;
        rootfsTarball = true;
      };
      mkWslStub = bootArgs: pkgs.runCommand "puredarwin-wsl-stub" {
        nativeBuildInputs = [ pkgs.e2fsprogs pkgs.fakeroot pkgs.cpio ];
      } ''
        stub=stub-root
        mkdir -p $stub/sbin $stub/dev $stub/mnt/root $stub/private/tmp
        # Take the stub's files from the rootfs itself so both always match
        # libSystem.B re-exports every library in /usr/lib/system, dyld needs them all
        tar -xzf ${wslImage}/rootfs.tar.gz -C $stub --wildcards \
          ./usr/libexec/wslinit ./usr/lib/dyld ./usr/lib/libSystem.B.dylib \
          './usr/lib/system/*.dylib' ./usr/lib/libobjc.A.dylib \
          ./usr/lib/libc++abi.dylib ./usr/lib/libc++.1.dylib
        mv $stub/usr/libexec/wslinit $stub/sbin/launchd
        chmod -R u+w $stub
        # mke2fs -d skips empty directories, so give the mount points a placeholder
        for d in dev mnt/root private/tmp; do touch $stub/$d/.keep; done
        fakeroot sh -c "chown -R 0:0 $stub && mke2fs -q -F -t ext4 -b 4096 -O ^orphan_file -L wsl-stub -d $stub ramdisk.img 16M"
        mkdir -p root/EFI/BOOT $out
        cp ramdisk.img root/ramdisk.img
        cp ${kcBuild}/kernel root/EFI/BOOT/kernel
        printf '%s' ${lib.escapeShellArg bootArgs} > root/EFI/BOOT/boot-args.txt
        (cd root && find . -type f | sed 's|^\./||' | sort | cpio -o -H newc --reproducible --quiet) > $out/initrd.cpio
      '';
      mkWslBundle = name: bootArgs: let
        loader = xnu-loader.packages.${system}.kernel-multiboot2.override {
          embeddedInitrd = "${mkWslStub bootArgs}/initrd.cpio";
        };
      in pkgs.runCommand name { } ''
        mkdir -p $out
        cp ${loader}/boot/xnu-loader.bzImage $out/puredarwin.bzImage
        cp ${wslImage}/rootfs.tar.gz $out/rootfs.tar.gz
        cat > $out/wslconfig.example <<'EOF'
[wsl2]
kernel=C:\\WSL\\PureDarwin\\puredarwin.bzImage
processors=1
networkingMode=none
dnsTunneling=false
guiApplications=false
telemetry=false
kernelBootTimeout=1800000
EOF
        cat > $out/install.ps1 <<'EOF'
# Installs PureDarwin as a WSL2 distribution. The kernel setting applies to every
# WSL2 distribution on this machine. An existing .wslconfig is kept as .wslconfig.bak
param([string]$Target = "C:\WSL\PureDarwin")
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $Target | Out-Null
Copy-Item "$PSScriptRoot\puredarwin.bzImage" $Target -Force
$config = Join-Path $env:USERPROFILE ".wslconfig"
wsl --shutdown
# WSL unpacks the tarball inside its utility VM, so import with the stock kernel first
if (Test-Path $config) { Move-Item $config "$config.bak" -Force }
wsl --import PureDarwin (Join-Path $Target "disk") "$PSScriptRoot\rootfs.tar.gz" --version 2
if ($LASTEXITCODE -ne 0) { throw "wsl --import failed" }
wsl --shutdown
# .wslconfig paths need doubled backslashes
$escaped = $Target.Replace('\', '\\')
(Get-Content "$PSScriptRoot\wslconfig.example").Replace('C:\\WSL\\PureDarwin', $escaped) | Set-Content $config
Write-Host "Done: wsl -d PureDarwin"
EOF
      '';
      runKernelMinimal = pkgs.writeShellApplication {
        name = "puredarwin-kernel-minimal";
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          image="''${PUREDARWIN_IMAGE:-${imageDriverTestBuild}/puredarwin-driver-test.img}"
          image_readonly_opt=""
          if [ ! -w "$image" ]; then
            image_readonly_opt=",snapshot=on"
          fi
          accel=tcg
          cpu="''${PUREDARWIN_VM_CPU:-Penryn}"
          if [ -w /dev/kvm ]; then
            accel=kvm
            cpu="''${PUREDARWIN_KVM_CPU:-host}"
          fi

          # Legacy IDE at 0x1f0: the loader's disk probe finds the ext4 root there
          exec qemu-system-x86_64 \
            -machine "q35,accel=$accel" \
            -cpu "$cpu" \
            -m "''${PUREDARWIN_VM_MEMORY:-4096}" \
            -smp "''${PUREDARWIN_VM_SMP:-2}" \
            -vga "''${PUREDARWIN_VM_VGA:-std}" \
            -kernel ${kernelBootMinimal}/xnu-loader.bzImage \
            -initrd ${kernelBootMinimal}/initrd.cpio \
            -device piix3-ide,id=legacy-ide \
            -drive "if=none,id=system,file=$image,format=raw$image_readonly_opt" \
            -device ide-hd,bus=legacy-ide.0,drive=system \
            -device virtio-net,netdev=net0 \
            -netdev user,id=net0 \
            -device qemu-xhci,id=xhci \
            -device usb-kbd,bus=xhci.0 \
            -device usb-mouse,bus=xhci.0 \
            -serial mon:stdio \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      # GRUB image runners. Legacy IDE so the loader's disk probe sees the root
      mkGrubLinuxRunner = { name, uefi }: pkgs.writeShellApplication {
        inherit name;
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          image="''${PUREDARWIN_IMAGE:-${imageGrubLinuxMinimalBuild}/puredarwin-grub-linux-minimal.img}"
          image_readonly_opt=""
          if [ ! -w "$image" ]; then
            image_readonly_opt=",snapshot=on"
          fi
          accel=tcg
          cpu="''${PUREDARWIN_VM_CPU:-Penryn}"
          if [ -w /dev/kvm ]; then
            accel=kvm
            cpu="''${PUREDARWIN_KVM_CPU:-host}"
          fi
          firmware_args=()
          ${lib.optionalString uefi ''
          state_dir="''${PUREDARWIN_VM_STATE_DIR:-$PWD/.${name}}"
          mkdir -p "$state_dir"
          if [ ! -e "$state_dir/OVMF_VARS.fd" ]; then
            cp ${x86Pkgs.OVMF.fd}/FV/OVMF_VARS.fd "$state_dir/OVMF_VARS.fd"
            chmod u+w "$state_dir/OVMF_VARS.fd"
          fi
          # a 2 GB 64-bit BAR window by default, PUREDARWIN_VM_MMIO64_MB=33554432 puts the BARs above 16 TiB
          firmware_args=(
            -fw_cfg "name=opt/ovmf/X-PciMmio64Mb,string=''${PUREDARWIN_VM_MMIO64_MB:-2048}"
            -drive "if=pflash,format=raw,readonly=on,file=${x86Pkgs.OVMF.fd}/FV/OVMF_CODE.fd"
            -drive "if=pflash,format=raw,file=$state_dir/OVMF_VARS.fd"
          )
          ''}

          exec qemu-system-x86_64 \
            -machine "q35,accel=$accel" \
            -cpu "$cpu" \
            -m "''${PUREDARWIN_VM_MEMORY:-4096}" \
            -smp "''${PUREDARWIN_VM_SMP:-2}" \
            -vga "''${PUREDARWIN_VM_VGA:-std}" \
            "''${firmware_args[@]}" \
            -device piix3-ide,id=legacy-ide \
            -drive "if=none,id=system,file=$image,format=raw$image_readonly_opt" \
            -device ide-hd,bus=legacy-ide.0,drive=system,bootindex=0 \
            -device virtio-net,netdev=net0 \
            -netdev user,id=net0 \
            -device qemu-xhci,id=xhci \
            -device usb-kbd,bus=xhci.0 \
            -device usb-mouse,bus=xhci.0 \
            -serial mon:stdio \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      runGrubLinuxMinimal = mkGrubLinuxRunner { name = "puredarwin-grub-linux-minimal"; uefi = false; };
      runGrubLinuxMinimalUefi = mkGrubLinuxRunner { name = "puredarwin-grub-linux-minimal-uefi"; uefi = true; };
      runArm64Uefi = pkgs.writeShellApplication {
        name = "puredarwin-arm64-uefi";
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          state_dir="''${PUREDARWIN_ARM64_UEFI_STATE_DIR:-$PWD/.puredarwin-arm64-uefi}"
          aavmf_code="''${PUREDARWIN_AAVMF_CODE:-${pkgs.pkgsCross.aarch64-multiplatform.OVMF.fd}/FV/AAVMF_CODE.fd}"
          aavmf_vars_template="''${PUREDARWIN_AAVMF_VARS_TEMPLATE:-${pkgs.pkgsCross.aarch64-multiplatform.OVMF.fd}/FV/AAVMF_VARS.fd}"
          aavmf_vars="''${PUREDARWIN_AAVMF_VARS:-$state_dir/AAVMF_VARS.fd}"

          mkdir -p "$state_dir"
          if [ "''${PUREDARWIN_ARM64_RESET_VARS:-0}" = 1 ]; then
            rm -f "$aavmf_vars"
          fi
          if [ ! -e "$aavmf_vars" ]; then
            cp "$aavmf_vars_template" "$aavmf_vars"
            chmod u+w "$aavmf_vars"
          fi

          exec qemu-system-aarch64 \
            -machine virt,gic-version=3 \
            -cpu "''${PUREDARWIN_ARM64_VM_CPU:-neoverse-n2}" \
            -m "''${PUREDARWIN_VM_MEMORY:-1024}" \
            -drive if=pflash,format=raw,unit=0,readonly=on,file="$aavmf_code" \
            -drive if=pflash,format=raw,unit=1,file="$aavmf_vars" \
            -device virtio-gpu-pci \
            -serial mon:stdio \
            -display "''${PUREDARWIN_ARM64_UEFI_DISPLAY:-gtk}" \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      runArm64Uboot = pkgs.writeShellApplication {
        name = "puredarwin-arm64-uboot";
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          image="''${PUREDARWIN_IMAGE:-}"
          if [ -z "$image" ]; then
            if [ -e "$PWD/puredarwin-arm64-virt.img" ]; then
              image="$PWD/puredarwin-arm64-virt.img"
            elif [ -e "$PWD/result/puredarwin-arm64-virt.img" ]; then
              image="$PWD/result/puredarwin-arm64-virt.img"
            else
              echo "puredarwin-arm64-uboot: no image found" >&2
              exit 1
            fi
          fi

          image_readonly_opt=""
          if [ ! -w "$image" ]; then
            image_readonly_opt=",snapshot=on"
          fi

          exec qemu-system-aarch64 \
            -machine virt,gic-version=3 \
            -cpu "''${PUREDARWIN_ARM64_VM_CPU:-neoverse-n2}" \
            -smp "''${PUREDARWIN_VM_SMP:-4}" \
            -m "''${PUREDARWIN_VM_MEMORY:-4096}" \
            -bios "${pkgs.pkgsCross.aarch64-multiplatform.ubootQemuAarch64}/u-boot.bin" \
            -drive if=none,id=system,file="$image",format=raw$image_readonly_opt \
            -device ich9-ahci,id=ahci0 \
            -device ide-hd,drive=system,bus=ahci0.0 \
            -serial mon:stdio \
            -display none \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      # machine and cpu: QEMU's words for them
      mkArm64VirtRunner = { name, machine, cpu }: pkgs.writeShellApplication {
        inherit name;
        runtimeInputs = [ pkgs.qemu ];
        text = ''
          set -euo pipefail

          state_dir="''${PUREDARWIN_ARM64_VM_STATE_DIR:-$PWD/.puredarwin-arm64-virt}"
          image="''${PUREDARWIN_IMAGE:-}"
          aavmf_code="''${PUREDARWIN_AAVMF_CODE:-${pkgs.pkgsCross.aarch64-multiplatform.OVMF.fd}/FV/AAVMF_CODE.fd}"
          aavmf_vars_template="''${PUREDARWIN_AAVMF_VARS_TEMPLATE:-${pkgs.pkgsCross.aarch64-multiplatform.OVMF.fd}/FV/AAVMF_VARS.fd}"
          aavmf_vars="''${PUREDARWIN_AAVMF_VARS:-$state_dir/AAVMF_VARS.fd}"

          vga_args=()
          if [ "''${PUREDARWIN_VM_VGA:-ramfb}" != none ]; then
            vga_args=(-device "''${PUREDARWIN_VM_VGA:-ramfb}")
          fi

          # PUREDARWIN_VM_VENUS=1 as in the x86 runners. PUREDARWIN_VM_HOSTGL names a host library dir (the Pi's v3dv setup) put first on the path,
          # and its v3dv-rdwr.so is preloaded when present.
          venus_args=()
          disk_iothread=""
          if [ -n "''${PUREDARWIN_VM_VENUS:-}" ]; then
            export LD_LIBRARY_PATH="''${PUREDARWIN_VM_HOSTGL:+$PUREDARWIN_VM_HOSTGL:}${pkgs.vulkan-loader}/lib''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
            if [ -e "''${PUREDARWIN_VM_HOSTGL:-/nonexistent}/v3dv-rdwr.so" ]; then
              export LD_PRELOAD="$PUREDARWIN_VM_HOSTGL/v3dv-rdwr.so"
            fi
            venus_args=(
              -device "virtio-gpu-gl-pci,venus=on,blob=on,hostmem=''${PUREDARWIN_VM_HOSTMEM:-1G}"
              -display "''${PUREDARWIN_VM_DISPLAY:-egl-headless,rendernode=''${PUREDARWIN_VM_RENDERNODE:-/dev/dri/renderD128}}"
              -object "iothread,id=io0"
            )
            disk_iothread=",iothread=io0"
          fi
          # PUREDARWIN_VM_DISPLAY outside venus too, e.g. none for a headless run
          display_args=()
          if [ -z "''${PUREDARWIN_VM_VENUS:-}" ] && [ -n "''${PUREDARWIN_VM_DISPLAY:-}" ]; then
            display_args=(-display "$PUREDARWIN_VM_DISPLAY")
          fi

          if [ -z "$image" ]; then
            if [ -e "$PWD/puredarwin-arm64-virt.img" ]; then
              image="$PWD/puredarwin-arm64-virt.img"
            elif [ -e "$PWD/result/puredarwin-arm64-virt.img" ]; then
              image="$PWD/result/puredarwin-arm64-virt.img"
            else
              echo "${name}: no image found, run nix build .#image-arm64-virt" >&2
              exit 1
            fi
          fi

          image_readonly_opt=""
          if [ ! -w "$image" ]; then
            image_readonly_opt=",snapshot=on"
          fi

          mkdir -p "$state_dir"
          if [ "''${PUREDARWIN_ARM64_RESET_VARS:-0}" = 1 ]; then
            rm -f "$aavmf_vars"
          fi
          if [ ! -e "$aavmf_vars" ]; then
            cp "$aavmf_vars_template" "$aavmf_vars"
            chmod u+w "$aavmf_vars"
          fi

          exec qemu-system-aarch64 \
            -machine ${machine} \
            -boot order=c,strict=on \
            -cpu "''${PUREDARWIN_ARM64_VM_CPU:-${cpu}}" \
            -smp "''${PUREDARWIN_VM_SMP:-4}" \
            -m "''${PUREDARWIN_VM_MEMORY:-4096}" \
            -drive if=pflash,format=raw,unit=0,readonly=on,file="$aavmf_code" \
            -drive if=pflash,format=raw,unit=1,file="$aavmf_vars" \
            -drive if=none,id=system,file="$image",format=raw$image_readonly_opt \
            -device "virtio-blk-pci,drive=system,bootindex=1$disk_iothread" \
            "''${vga_args[@]}" \
            "''${venus_args[@]}" \
            "''${display_args[@]}" \
            -device virtio-net-pci,netdev=net0 \
            -netdev user,id=net0,hostfwd=tcp::2223-:22 \
            -device qemu-xhci,id=xhci \
            -device usb-kbd,bus=xhci.0 \
            -device usb-mouse,bus=xhci.0 \
            -serial mon:stdio \
            -no-reboot \
            -no-shutdown \
            "$@"
        '';
      };
      runArm64Virt = mkArm64VirtRunner { name = "puredarwin-arm64-virt"; machine = "virt,gic-version=3"; cpu = "neoverse-n2"; };
      # on an arm64 machine, with the interrupt controller it has
      runArm64Kvm = mkArm64VirtRunner { name = "puredarwin-arm64-kvm"; machine = "virt,gic-version=host,accel=kvm"; cpu = "host"; };
    in {
      darwin-cross-toolchain = darwinCrossToolchain;
      native-ld = nativeLd;
      kc = kcBuild;
      kc-debug = kcDebugBuild;
      kc-arm64-debug = kcArm64DebugBuild;
      kc-arm64 = kcArm64ReleaseBuild;
      kc-arm64-a733 = kcArm64A733ReleaseBuild;
      kc-arm64-t8010-debug = kcArm64T8010DebugBuild;
      kc-arm64-s8000-debug = kcArm64S8000DebugBuild;
      kc-arm64-t8103-debug = kcArm64T8103DebugBuild;
      image-arm64-t8103 = imageArm64T8103Build;
      ramdisk-arm64-t8010 = ramdiskArm64T8010Build;
      ramdisk-arm64-s8000 = ramdiskArm64S8000Build;
      ramdisk-arm64-sun50i = ramdiskArm64Sun50iBuild;
      ramdisk-arm64-tegra210 = ramdiskArm64Tegra210Build;
      ramdisk-arm64-tegra210-sd = ramdiskArm64Tegra210SdBuild;
      ramdisk-arm64-tegra210-sd-desktop = ramdiskArm64Tegra210SdDesktopBuild;
      ramdisk-arm64-tegra210-mainline-dtb = ramdiskArm64Tegra210MainlineDtbBuild;
      ramdisk-arm64-tegra210-sd-mainline-dtb = ramdiskArm64Tegra210SdMainlineDtbBuild;
      ramdisk-arm64-sc8280xp = ramdiskArm64Sc8280xpBuild;
      ramdisk-arm64-sdm670 = ramdiskArm64Sdm670Build;
      loader-arm64-yoga-slim7x = yogaLoader;
      image-arm64-yoga-slim7x = ramdiskArm64T8010Build.override {
        netbootOnly = false;
        boardDtb = yogaDtb;
        xnuLoader = yogaLoader;
        kc = yogaKc;
        espMB = 384;
        rootMB = 512;
        bootArgs = "debug=0x218 -nogzalloc_mode keepsyms=1 serial=0 hid-legacy-shim=1 msgbuf=1048576 pdmsmfb=1 gopconsole=1 rd=md0 vm_compression_limit=65536 use_contiguous_hint=0";
        imageFileName = "puredarwin-arm64-yoga-slim7x.img";
      };
      image-arm64-yoga-slim7x-desktop = imageArm64YogaDesktopBuild;
      image-arm64-sc8280xp = imageArm64Sc8280xpBuild;
      bootimg-arm64-sdm670-sargo = bootimgArm64Sdm670 "sargo";
      bootimg-arm64-sdm670-bonito = bootimgArm64Sdm670 "bonito-tianma";
      kc-arm64-t8010 = kcArm64T8010ReleaseBuild;
      kc-arm64-virt4k-debug = kcArm64Virt4kDebugBuild;
      kc-arm64-sun50i = kcArm64Sun50iReleaseBuild;
      kc-arm64-tegra210 = kcArm64Tegra210Build;
      kc-arm64-msm8916 = kcArm64Msm8916Build;
      kc-arm64-sun50i-debug = kcArm64Sun50iDebugBuild;
      kc-arm64-sc8280xp = kcArm64Sc8280xpReleaseBuild;
      kc-arm64-sdm670 = kcArm64Sdm670Build;
      kc-arm64-sc8280xp-debug = kcArm64Sc8280xpDebugBuild;
      kc-arm64-bcm2837 = kcArm64Bcm2837ReleaseBuild;
      kc-arm64-bcm2837-debug = kcArm64Bcm2837DebugBuild;
      corefoundation = pd.corefoundation;
      icucore = pd.icu;
      libcxxabi-dylib = pd.libcxxabiDylib;
      libcxx-dylib = pd.libcxxDylib;
      libcxx-test = pd.libcxxTest;
      mesa = pd.mesaBuild;
      libobjc = pd.libobjc;
      objc-test = pd.objcTest;
      foundation = pd.foundation;
      autoconf = pd.autoconf;
      automake = pd.automake;
      iokit = pd.iokit;
      coreServices = pd.coreservices;
      security = pd.security;
      symptomReporter = pd.symptomReporter;
      systemstarter = pd.systemStarter;
      launchd = pd.launchd;
      launchctl = pd.launchctl;
      image-arm64-virt = imageArm64VirtBuild;
      image-arm64-virt-debug = imageArm64VirtDebugBuild;
      image-arm64-bcm2837 = imageArm64Bcm2837Build;
      image-arm64-virt-minimal = imageArm64VirtMinimalBuild;
      image-arm64-virt-pdpolyglot = imageArm64VirtPdpolyglotBuild;
      netboot-arm64-virt-minimal = netbootArm64VirtMinimalBuild;
      image-arm64-virt-minimal-release = imageArm64VirtMinimalReleaseBuild;
      image-arm64-virt-wayland = imageArm64VirtWaylandBuild;
      image-arm64-virt-full = imageArm64VirtFullBuild;
      image-arm64-virt-wayland-debug = imageArm64VirtWaylandDebugBuild;
      image-hfs = imageHfsBuild;
      image-apfs = imageApfsBuild;
      image-debug = imageDebugBuild;
      onyx2d = pd.onyx2d;
      coregraphics = pd.coregraphics;
      coretext = pd.coretext;
      coredata = pd.coredata;
      pd-epoll-shim = pd.epollShim;
      tllist = pd.tllist;
      fcft = pd.fcft;
      foot = pd.foot;
      cairo-nox = pd.cairoNox;
      dbus-nox = pd.dbusNox;
      mesa-nox = pd.mesaNox;
      opengl-framework-nox = pd.openglFrameworkNox;
      mesa-demos-nox = pd.mesaDemosNox;
      image-wayland = imageWaylandBuild;
      image-wayland-copied = imageWaylandCopiedBuild;
      image-wayland-cache = imageWaylandCacheBuild;
      # the same image under the desktop's name
      image-argon = imageWaylandBuild;
      # the Argon image with one local account, so it boots to the login screen
      image-login-test = imageWaylandBuild.override {
        defaultUser = { name = "tester"; realName = "Test Person"; password = "argon"; };
        autoLogin = false;
      };
      # image-wayland with drm's driver and kms debug output on and the firmware loads logged, to find why a gpu
      # driver gives up
      image-amdgpu-debug = imageWaylandBuild.override (old: {
        bootArgs = old.bootArgs + " drm_debug=0x6 fbsdkpi_debug=1";
        imageFileName = "puredarwin-amdgpu-debug.img";
      });
      # image-wayland plus AppKit's sources and recipe, so pd-rebuild can rebuild AppKit inside the VM, dev only
      image-wayland-dev = imageWaylandBuild.override (old: {
        extraPackages = old.extraPackages ++ [ pd.appkit-dev-bundle ];
        imageFileName = "puredarwin-wayland-dev.img";
      });
      # image-wayland without wine and web.app (webkitgtk)
      image-wayland-smallpkgs = imageWaylandBuild.override (old: {
        extraPackages = builtins.filter (p: !(builtins.elem p [
          pd.wine pd.cabextract pd.winetricks pd.dxvk pd.webkitgtk pd.web
        ])) old.extraPackages;
        imageFileName = "puredarwin-wayland-smallpkgs.img";
      });
      # image-wayland-smallpkgs plus appkit's sources and recipe, dev only
      image-wayland-smallpkgs-dev = imageWaylandBuild.override (old: {
        extraPackages = builtins.filter (p: !(builtins.elem p [
          pd.wine pd.cabextract pd.winetricks pd.dxvk pd.webkitgtk pd.web
        ])) old.extraPackages ++ [ pd.appkit-dev-bundle ];
        imageFileName = "puredarwin-wayland-smallpkgs-dev.img";
      });
      image-wayland-minimal = imageWaylandMinimalBuild;
      image-installer = imageInstallerBuild;
      image-installer-cli = imageInstallerCliBuild;
      iso-installer = isoInstallerBuild;
      wlroots-nox = pd.wlrootsNox;
      sway-nox = pd.swayNox;
      gtk3-nox = pd.gtk3Nox;
      image-minimal = imageMinimalBuild;
      image-driver-test = imageDriverTestBuild;
      e2fsprogs = pd.e2fsprogs;
      image-tools-test = imageToolsTestBuild;
      image-frameworks-test = imageFrameworksTestBuild;
      image-cg-test = imageCgTestBuild;
      msdos-cmds = pd.msdosCmds;
      pdbless = pd.pdbless;
      image-aux-test = imageAuxTestBuild;
      image-rebuild-kc-test = imageRebuildKcTestBuild;
      image-store-minimal = imageStoreMinimalBuild;
      image-builder = imageBuilderBuild;
      # the 32-bit uefi loader, so other images can carry it next to BOOTX64.EFI
      xnu-loader-ia32 = xnuLoaderIa32;
      inherit x86System;
      xorg = pd.xorg;
      libxcvt = pd.libxcvt;
      userland = pd.userland;
      vm-runner = runVm;
      kvm-runner = runKvm;
      app-compat-runner = runAppCompat;
      compat-ci-runner = runCompatCi;
      xcode-acceptance-runner = runXcodeAcceptance;
      # nix run .#pd.x86_64.appsweep -- IMAGE OUTDIR
      appsweep = appSweep;
      # the userland-only system trees pdlinux runs on: pd.x86_64.pdlinux-system-tree, pd.arm64.pdlinux-system-tree
      pdlinux-system-tree = pdlinuxTreeFull;
      pdlinux-system-tree-cli = pdlinuxTreeCli;
      pdlinux-system-tree-base = pdlinuxTreeBase;
      # the trees above as tiers that only add files, for images whose layers build on one another
      pdlinux-tree-tiers = {
        base = pdlinuxTreeBase;
        cli = pdlinuxTreeExtra "pdlinux-tree-cli-extra" pdlinuxTreeCli pdlinuxTreeBase;
        gui = pdlinuxTreeExtra "pdlinux-tree-gui-extra" pdlinuxTreeFull pdlinuxTreeCli;
      };
      pdlinux-system-tree-arm64 = arm64DesktopTree;
      vm-ia32-runner = runVmIa32;
      kvm-ia32-runner = runKvmIa32;
      vm-legacy-runner = runVmLegacy;
      kvm-legacy-runner = runKvmLegacy;
      kernel-minimal-runner = runKernelMinimal;
      grub-linux-minimal-runner = runGrubLinuxMinimal;
      grub-linux-minimal-uefi-runner = runGrubLinuxMinimalUefi;
      kernel-boot-minimal = kernelBootMinimal;
      wsl = mkWslBundle "puredarwin-wsl" wslBootArgs;
      wsl-debug = mkWslBundle "puredarwin-wsl-debug" wslDebugBootArgs;
      arm64-virt-runner = runArm64Virt;
      arm64-kvm-runner = runArm64Kvm;
      # image-arm64-virt-full on virtio-gpu: nix run .#pd.arm64-virt-full.runners... (PUREDARWIN_VM_VENUS=1 for venus)
      arm64-virt-full-runner = pkgs.writeShellApplication {
        name = "puredarwin-arm64-virt-full";
        text = ''
          export PUREDARWIN_IMAGE="''${PUREDARWIN_IMAGE:-${imageArm64VirtFullBuild}/puredarwin-arm64-virt-full.img}"
          export PUREDARWIN_VM_VGA="''${PUREDARWIN_VM_VGA:-virtio-gpu-pci}"
          export PUREDARWIN_VM_MEMORY="''${PUREDARWIN_VM_MEMORY:-6144}"
          export PUREDARWIN_ARM64_VM_STATE_DIR="''${PUREDARWIN_ARM64_VM_STATE_DIR:-$PWD/.puredarwin-arm64-virt-full}"
          exec ${runArm64Virt}/bin/puredarwin-arm64-virt "$@"
        '';
      };
      arm64-uefi-runner = runArm64Uefi;
      arm64-uboot-runner = runArm64Uboot;
    }
    # the 4 KiB virt loader is only on xnu-loader's virt4k branch so far, the image exists once the pinned loader has it
    // lib.optionalAttrs (xnu-loader.packages.${system} ? arm64-virt-4k) {
      image-arm64-virt4k-wayland = imageArm64Virt4kWaylandBuild;
    };

  linuxApps =
    let
      runVm = linuxPackages.vm-runner;
      runKvm = linuxPackages.kvm-runner;
      runVmLegacy = linuxPackages.vm-legacy-runner;
      runKvmLegacy = linuxPackages.kvm-legacy-runner;
      runVmIa32 = linuxPackages.vm-ia32-runner;
      runKvmIa32 = linuxPackages.kvm-ia32-runner;
      runVirt = linuxPackages.arm64-virt-runner;
    in {
      default = {
        type = "app";
        program = "${runVm}/bin/puredarwin-vm";
      };
      vm = {
        type = "app";
        program = "${runVm}/bin/puredarwin-vm";
      };
      app-compat = {
        type = "app";
        program = "${linuxPackages.app-compat-runner}/bin/puredarwin-app-compat";
      };
      compat-ci = {
        type = "app";
        program = "${linuxPackages.compat-ci-runner}/bin/puredarwin-compat-ci";
      };
      xcode-acceptance = {
        type = "app";
        program = "${linuxPackages.xcode-acceptance-runner}/bin/xcode-acceptance";
      };
      grub-linux-minimal = {
        type = "app";
        program = "${linuxPackages.grub-linux-minimal-runner}/bin/puredarwin-grub-linux-minimal";
      };
      grub-linux-minimal-uefi = {
        type = "app";
        program = "${linuxPackages.grub-linux-minimal-uefi-runner}/bin/puredarwin-grub-linux-minimal-uefi";
      };
      kernel-minimal = {
        type = "app";
        program = "${linuxPackages.kernel-minimal-runner}/bin/puredarwin-kernel-minimal";
      };
      vm-legacy = {
        type = "app";
        program = "${runVmLegacy}/bin/puredarwin-vm-legacy";
      };
      arm64-virt = {
        type = "app";
        program = "${runVirt}/bin/puredarwin-arm64-virt";
      };
      arm64-uefi = {
        type = "app";
        program = "${linuxPackages.arm64-uefi-runner}/bin/puredarwin-arm64-uefi";
      };
      arm64-uboot = {
        type = "app";
        program = "${linuxPackages.arm64-uboot-runner}/bin/puredarwin-arm64-uboot";
      };
      kvm = {
        type = "app";
        # the arm64 image on an arm64 machine
        program = if pkgs.stdenv.hostPlatform.isAarch64
          then "${linuxPackages.arm64-kvm-runner}/bin/puredarwin-arm64-kvm"
          else "${runKvm}/bin/puredarwin-kvm";
      };
      kvm-legacy = {
        type = "app";
        program = "${runKvmLegacy}/bin/puredarwin-kvm-legacy";
      };
      vm-ia32 = {
        type = "app";
        program = "${runVmIa32}/bin/puredarwin-vm-ia32";
      };
      kvm-ia32 = {
        type = "app";
        program = "${runKvmIa32}/bin/puredarwin-kvm-ia32";
      };
    };
in {
  inherit
    fullBuild
    splitBaseSystem
    splitBaseSystemStripped
    splitBaseSystemMinimal
    imageExtraPackageSet
    commonPackages
    linuxPackages
    linuxApps
    ;
}
