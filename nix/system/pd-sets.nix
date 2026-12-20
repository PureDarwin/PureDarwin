# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pd-sets.nix - the PureDarwin package sets by target (nix/pd/scope.nix) and the names the rest of the system reads from them.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) appleSdk arm64 arm64CrossToolchain asmjitSrc atspi2CoreNoxBuild cairoGobjectNoxBuild cctoolsSource
    clangCrossBuild compilerRtBuild coreFoundationArm64Build coreFoundationSource coreServicesSource
    darwinCrossToolchain diskArbitrationSource foundationArm64Build foundationSource gluNoxBuild gtk3NoxBuild
    harfbuzzNoxBuild hostOtoolBuild iig-tools iokitCFSource lib libSystemArm64Build libSystemBuild libSystemSource
    libcxxDylibArm64Build libcxxDylibSource libcxxabiDylibArm64Build libepoxyNoxBuild libobjcArm64Build libzDylibBuild
    linux614Src linux73Src llvmCrossBuild mesaGpuBuild mesaNoxBuild metalObjcPdNoxBuild metalPdBuild mingwAarch64
    mkPureDarwinBuild mkSharedXorgLib mkSystemConfigurationBuild nativeLd nativeMesonToolsDir nativeMigcom objcSource
    openglFrameworkNoxBuild opensslThreadsBuild pangoNoxBuild pkgs protocolBufferSource securitySource
    symptomReporterSource systemConfigurationBuild userlandSource userlandSourceFor utilityApp vteSrc wirelessDiagnosticsSource
    xkbcommonNoxBuild xvfbZlibBuild;
  # the PureDarwin package sets, one per target (see nix/pd/scope.nix)
  pdScope = import ../pd/scope.nix {
    inherit lib pkgs;
    shared = {
      appleSdk = appleSdk;
      asmjitSrc = asmjitSrc;
      coreFoundationSource = coreFoundationSource;
      coreServicesSource = coreServicesSource;
      foundationSource = foundationSource;
      libSystemSource = libSystemSource;
      libcxxDylibSource = libcxxDylibSource;
      mingwAarch64 = mingwAarch64;
      mkPureDarwin = mkPureDarwinBuild;
      nativeMesonToolsDir = nativeMesonToolsDir;
      nativeMigcom = nativeMigcom;
      objcSource = objcSource;
      protocolBufferSource = protocolBufferSource;
      swiftToolchain = swiftToolchain;
      wirelessDiagnosticsSource = wirelessDiagnosticsSource;
      cctoolsSource = cctoolsSource;
      diskArbitrationSource = diskArbitrationSource;
      iokitCFSource = iokitCFSource;
      linux614Src = linux614Src;
      linux73Src = linux73Src;
      mkSharedXorgLib = mkSharedXorgLib;
      mkSystemConfiguration = mkSystemConfigurationBuild;
      securitySource = securitySource;
      symptomReporterSource = symptomReporterSource;
      userlandSource = userlandSource;
      userlandSourceFor = userlandSourceFor;
      vteSrc = vteSrc;
      iig-tools = iig-tools;
    };
  };
  pd.x86_64 = pdScope {
    inherit darwinCrossToolchain nativeLd;
    # the packages not yet in nix/pd/packages.nix, by their scope names
    bridge = {
      atspi2CoreNoxBuild = atspi2CoreNoxBuild;
      cairoGobjectNoxBuild = cairoGobjectNoxBuild;
      clang = clangCrossBuild;
      compilerRt = compilerRtBuild;
      darwinCrossToolchain = darwinCrossToolchain;
      glu = gluNoxBuild;
      gtk3NoxBuild = gtk3NoxBuild;
      harfbuzzNoxBuild = harfbuzzNoxBuild;
      hostOtool = hostOtoolBuild;
      libepoxyNoxBuild = libepoxyNoxBuild;
      libz = libzDylibBuild;
      llvm = llvmCrossBuild;
      mesa = mesaNoxBuild;
      mesaDefaultBuild = mesaGpuBuild;
      metalObjcPdNoxBuild = metalObjcPdNoxBuild;
      metalPd = metalPdBuild;
      nativeLd = nativeLd;
      openglFramework = openglFrameworkNoxBuild;
      opensslThreadsBuild = opensslThreadsBuild;
      pangoNoxBuild = pangoNoxBuild;
      utilityApp = utilityApp;
      xkbcommonNoxBuild = xkbcommonNoxBuild;
    };
  };
  ncursesBuild = pd.x86_64.ncurses;
  libiconvBuild = pd.x86_64.libiconv;
  toyboxBuild = pd.x86_64.toybox;
  nanoBuild = pd.x86_64.nano;
  # the DLLs are the same on any host, nixpkgs only offers dxvk on x86 so other hosts take it from gnu64
  dxvkBuild = pd.x86_64.dxvk;
  winetricksBuild = pd.x86_64.winetricks;
  cabextractBuild = pd.x86_64.cabextract;
  xxdBuild =
    pkgs.callPackage ../pkgs/toolchain/xxd.nix {
      inherit darwinCrossToolchain nativeLd;
      libSystem = libSystemBuild;
      tinyxxd = pkgs.tinyxxd;
    };
  xzBuild = pd.x86_64.xz;
  e2fsprogsBuild = pd.x86_64.e2fsprogs;
  bzip2Build = pd.x86_64.bzip2;
  unzipBuild = pd.x86_64.unzip;
  bmakeBuild = pd.x86_64.bmake;
  gnumakeBuild = pd.x86_64.gnumake;
  pkgconfBuild = pd.x86_64.pkgconf;
  mesonBuild = pd.x86_64.meson;
  cmakeBuild = pd.x86_64.cmake;
  # Nix and its static dependencies (see nix/pkgs/nix).
  nixPortPackages =
    import ../pkgs/nix {
      inherit lib pkgs darwinCrossToolchain nativeLd;
      libSystem = libSystemBuild;
      libcxxDylib = libcxxDylibBuild;
      libcxxabiDylib = libcxxabiDylibBuild;
      openssl = opensslBuild;
      zlib = xvfbZlibBuild;
      xz = xzBuild;
      curl = curlBuild;
      corefoundation = coreFoundationBuild;
      systemConfiguration = systemConfigurationBuild;
    };
  ninjaBuild = pd.x86_64.ninja;
  gnum4Build = pd.x86_64.gnum4;
  autoconfBuild = pd.x86_64.autoconf;
  automakeBuild = pd.x86_64.automake;
  bisonBuild = pd.x86_64.bison;
  flexBuild = pd.x86_64.flex;
  pythonBuild = pd.x86_64.python;
  perlBuild = pd.x86_64.perl;
  zshBuild = pd.x86_64.zsh;
  bashBuild = pd.x86_64.bash;
  fileBuild = pd.x86_64.file;
  opensslBuild = pd.x86_64.openssl;
  curlBuild = pd.x86_64.curl;
  opensshBuild = pd.x86_64.openssh;
  gitBuild = pd.x86_64.git;
  migcomDarwinBuild =
    pkgs.callPackage ../pkgs/toolchain/migcom-darwin.nix {
      inherit darwinCrossToolchain nativeLd;
      libSystem = libSystemBuild;
    };
  pdblessBuild = pd.x86_64.pdbless;
  msdosCmdsBuild = pd.x86_64.msdosCmds;
  ioregBuild = pd.x86_64.ioreg;
  xkbcommonBuild = pd.x86_64.xkbcommon;
  waylandScannerBuild = pd.x86_64.waylandScanner;
  waylandProtocolsBuild = pd.x86_64.waylandProtocols;
  neuwldBuild = pd.x86_64.neuwld;
  neuswcBuild = pd.x86_64.neuswc;
  wlrootsBuild = pd.x86_64.wlroots;
  swayBuild = pd.x86_64.sway;
  # Wayland-only image: wlroots/sway rebuilt without the Xwayland
  # backend so nothing on the image links libxcb.
  wlrootsNoxBuild = pd.x86_64.wlrootsNox;
  swayNoxBuild = pd.x86_64.swayNox;
  tllistBuild = pd.x86_64.tllist;
  fcftBuild = pd.x86_64.fcft;
  footBuild = pd.x86_64.foot;
  pdEpollShimBuild = pd.x86_64.epollShim;
  waylandBuild = pd.x86_64.wayland;
  fastfetchBuild = pd.x86_64.fastfetch;
  xtermBuild = pd.x86_64.xterm;
  icuCoreBuild = pd.x86_64.icu;
  coreFoundationBuild = pd.x86_64.corefoundation;
  libcxxabiDylibBuild = pd.x86_64.libcxxabiDylib;

  libcxxDylibBuild = pd.x86_64.libcxxDylib;
  libcxxTestBuild = pd.x86_64.libcxxTest;
  libobjcBuild = pd.x86_64.libobjc;
  asmjitTestBuild = pd.x86_64.asmjit-test;
  elfaotBuild = pd.x86_64.elfaot;
  elfaotDarwinBuild = pd.x86_64.elfaotDarwin;
  elftransStageBuild = pd.x86_64.elftrans-stage;
  elftransBuild = pd.x86_64.elftrans;
  objcTestBuild = pd.x86_64.objcTest;
  foundationBuild = pd.x86_64.foundation;
  swiftToolchain = pkgs.callPackage ../pkgs/toolchain/swift-toolchain.nix { };
  swiftRuntimeBuild = pd.x86_64.swiftRuntime;
  swiftRuntimeArm64Build = swiftRuntimeBuild.override {
    darwinCrossToolchain = arm64CrossToolchain;
    targetTriple = "arm64-apple-darwin20.4";
    libSystem = arm64.libSystemArm64Build;
    libobjc = libobjcArm64Build;
    libcxxDylib = libcxxDylibArm64Build;
    libcxxabiDylib = libcxxabiDylibArm64Build;
    corefoundation = coreFoundationArm64Build;
    foundation = foundationArm64Build;
  };
  frameworkCompatArm64Build = arm64.pdArm64."framework-compat";
  protocolBufferBuild = pd.x86_64.protocolBuffer;
  wirelessDiagnosticsBuild = pd.x86_64.wirelessDiagnostics;
  iokitBuild = pd.x86_64.iokit;
  coreServicesBuild = pd.x86_64.coreservices;
  openglFrameworkBuild = pd.x86_64.openglFrameworkBuild;
  appkitBuild = pd.x86_64.appkit;
  windowserverBuild = pd.x86_64.windowserver;
  applicationservicesBuild = pd.x86_64.applicationservices;
  corevideoBuild = pd.x86_64.corevideo;
  quartzcoreBuild = pd.x86_64.quartzcore;
  # arm64 twins of the remaining image packages and their dependency
  # closure, generated from the x86 wiring: toolchain/triple/libSystem
  # come from mkArm64Build, and each package's own PureDarwin deps are
  # pointed at their arm64 builds.

in
{ inherit appkitBuild applicationservicesBuild asmjitTestBuild autoconfBuild automakeBuild bashBuild bisonBuild
    bmakeBuild bzip2Build cabextractBuild cmakeBuild coreFoundationBuild coreServicesBuild corevideoBuild curlBuild
    dxvkBuild e2fsprogsBuild elfaotBuild elfaotDarwinBuild elftransBuild elftransStageBuild fastfetchBuild fcftBuild
    fileBuild flexBuild footBuild foundationBuild frameworkCompatArm64Build gitBuild gnum4Build gnumakeBuild
    icuCoreBuild iokitBuild ioregBuild libcxxDylibBuild libcxxTestBuild libcxxabiDylibBuild libiconvBuild libobjcBuild
    mesonBuild migcomDarwinBuild msdosCmdsBuild nanoBuild ncursesBuild neuswcBuild neuwldBuild ninjaBuild
    nixPortPackages objcTestBuild openglFrameworkBuild opensshBuild opensslBuild pd pdEpollShimBuild pdScope
    pdblessBuild perlBuild pkgconfBuild protocolBufferBuild pythonBuild quartzcoreBuild swayBuild swayNoxBuild
    swiftRuntimeArm64Build swiftRuntimeBuild swiftToolchain tllistBuild toyboxBuild unzipBuild waylandBuild
    waylandProtocolsBuild waylandScannerBuild windowserverBuild winetricksBuild wirelessDiagnosticsBuild wlrootsBuild
    wlrootsNoxBuild xkbcommonBuild xtermBuild xxdBuild xzBuild zshBuild; }
