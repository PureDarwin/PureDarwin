# packages.nix - the PureDarwin packages, once for every target; callPackage fills PureDarwin dependencies from the
# target's set, the arguments given here are the nixpkgs inputs a recipe builds from
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage }:

let
  rebuildRecipe = import ../lib/rebuild-recipe.nix { inherit lib; inherit (pkgs) runCommand python3; };
  appkitRebuild = pd: rebuildRecipe {
    pkg = pd.appkit;
    name = "AppKit";
    inherit (pd.appkit) ccLine;
    # headers added since the image was built get staged like the rest
    prepare = ''
      for h in $(find . -name '*.h' -not -path './staged/*'); do
        [ -e staged/AppKit/$(basename $h) ] || ln -s ../../$h staged/AppKit/
      done
    '';
    relinkCopies = [ "staged/AppKit" ];
  };
  # Ladybird browser port: its small dependencies, as pd.<target>.ladybird-<name>
  ladybirdDeps = callPackage ../pkgs/ladybird/deps.nix { inherit pkgs; };
  ladybirdExtraDeps = callPackage ../pkgs/ladybird/extra-deps.nix { inherit pkgs ladybirdDeps; openssl = self.opensslThreads; appkit = self.appkit-sdk; };
in
{
  ncurses = callPackage ../pkgs/base/ncurses.nix {
    ncurses = pkgs.ncurses;
    appleSdk = pkgs.appleSdk;
  };
  libiconv = callPackage ../pkgs/base/libiconv.nix {
    libiconvReal = pkgs.libiconvReal;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  zsh = callPackage ../pkgs/base/zsh.nix {
    zsh = pkgs.zsh;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  bash = callPackage ../pkgs/base/bash.nix {
    bash = pkgs.bash;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
    gnumake = pkgs.gnumake;
  };
  akff-test = callPackage ../pkgs/apple/akff-test.nix {
    src = ../../src/Tests/appkit-ff;
  };
  appFrameworks = callPackage ../pkgs/apple/app-frameworks.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    zlibHeaders = pkgs.zlib.dev;
    vulkanHeaders = pkgs.vulkan-headers;
    libvaHeaders = pkgs.libva-minimal.dev;
    srcs = {
                    CoreMedia = ../../src/Frameworks/CoreMedia;
                    UniformTypeIdentifiers = ../../src/Frameworks/UniformTypeIdentifiers;
                    GSS = ../../src/Frameworks/GSS;
                    ColorSync = ../../src/Frameworks/ColorSync;
                    WebKit = ../../src/Frameworks/WebKit;
                    libcompression = ../../src/Libraries/libcompression;
                    ImageIO = ../../src/Frameworks/ImageIO;
                    UserNotifications = ../../src/Frameworks/UserNotifications;
                    ScreenCaptureKit = ../../src/Frameworks/ScreenCaptureKit;
                    GameKit = ../../src/Frameworks/GameKit;
                    GameController = ../../src/Frameworks/GameController;
                    ForceFeedback = ../../src/Frameworks/ForceFeedback;
                    OpenAL = ../../src/Frameworks/OpenAL;
                    CoreHaptics = ../../src/Frameworks/CoreHaptics;
                    ModelIO = ../../src/Frameworks/ModelIO;
                    VideoToolbox = ../../src/Frameworks/VideoToolbox;
                    AVFoundation = ../../src/Frameworks/AVFoundation;
                    MediaPlayer = ../../src/Frameworks/MediaPlayer;
                    CoreMIDI = ../../src/Frameworks/CoreMIDI;
                    AuthenticationServices = ../../src/Frameworks/AuthenticationServices;
                    LocalAuthentication = ../../src/Frameworks/LocalAuthentication;
                    CoreLocation = ../../src/Frameworks/CoreLocation;
                    Vision = ../../src/Frameworks/Vision;
                    ServiceManagement = ../../src/Frameworks/ServiceManagement;
                    IOBluetooth = ../../src/Frameworks/IOBluetooth;
                    Accessibility = ../../src/Frameworks/Accessibility;
                    AddressBook = ../../src/Frameworks/AddressBook;
                    HIServices = ../../src/Frameworks/HIServices;
                    libcups = ../../src/Libraries/libcups;
                    Accelerate = ../../src/Frameworks/Accelerate;
                    AVFAudio = ../../src/Frameworks/AVFAudio;
                    CoreBluetooth = ../../src/Frameworks/CoreBluetooth;
                    CoreImage = ../../src/Frameworks/CoreImage;
                    CoreMediaIO = ../../src/Frameworks/CoreMediaIO;
                    PDUSBVideo = ../../src/Kernel/Extensions/Media/PDUSBVideo;
                    CoreML = ../../src/Frameworks/CoreML;
                    CoreSpotlight = ../../src/Frameworks/CoreSpotlight;
                    Intents = ../../src/Frameworks/Intents;
                    Photos = ../../src/Frameworks/Photos;
                    QTKit = ../../src/Frameworks/QTKit;
                    GLKit = ../../src/Frameworks/GLKit;
                    CloudKit = ../../src/Frameworks/CloudKit;
                    Contacts = ../../src/Frameworks/Contacts;
                    MetricKit = ../../src/Frameworks/MetricKit;
                    Speech = ../../src/Frameworks/Speech;
                    CallKit = ../../src/Frameworks/CallKit;
                    ScriptingBridge = ../../src/Frameworks/ScriptingBridge;
                    AVKit = ../../src/Frameworks/AVKit;
                    PDFKit = ../../src/Frameworks/PDFKit;
                    SpriteKit = ../../src/Frameworks/SpriteKit;
                    CoreWLAN = ../../src/Frameworks/CoreWLAN;
                    CryptoTokenKit = ../../src/Frameworks/CryptoTokenKit;
                    MediaAccessibility = ../../src/Frameworks/MediaAccessibility;
                    ImageCaptureCore = ../../src/Frameworks/ImageCaptureCore;
                    Network = ../../src/Frameworks/Network;
                    PCSC = ../../src/Frameworks/PCSC;
                    Quartz = ../../src/Frameworks/Quartz;
                    OSAKit = ../../src/Frameworks/OSAKit;
                    ExceptionHandling = ../../src/Frameworks/ExceptionHandling;
                    JavaRuntimeSupport = ../../src/Frameworks/JavaRuntimeSupport;
                    QuickLookThumbnailing = ../../src/Frameworks/QuickLookThumbnailing;
                    OpenDirectory = ../../src/Frameworks/OpenDirectory;
                    SafariServices = ../../src/Frameworks/SafariServices;
                    SecurityInterface = ../../src/Frameworks/SecurityInterface;
                    QuickLookUI = ../../src/Frameworks/QuickLookUI;
                    StoreKit = ../../src/Frameworks/StoreKit;
                    WidgetKit = ../../src/Frameworks/WidgetKit;
                    LocalAuthenticationEmbeddedUI = ../../src/Frameworks/LocalAuthenticationEmbeddedUI;
                    SkyLight = ../../src/Frameworks/SkyLight;
                    CoreAnalytics = ../../src/Frameworks/CoreAnalytics;
                    RecapPerformanceTesting = ../../src/Frameworks/RecapPerformanceTesting;
                  };
  };
  appkit = callPackage ../pkgs/apple/appkit.nix {
    src = ../../src/Frameworks/AppKit;
    appleSdk = pkgs.appleSdk;
    fetchFromGitHub = pkgs.fetchFromGitHub;
    librsvg = pkgs.librsvg;
  };
  # AppKit's headers and a tbd of its exports, what packages that only compile and link against AppKit take in place of
  # appkit, so a change inside AppKit does not rebuild them (nix/pkgs/apple/appkit-sdk)
  appkit-sdk = callPackage ../pkgs/apple/appkit-sdk {
    src = ../../src/Frameworks/AppKit;
  };
  # fails when appkit-sdk's export list and the built AppKit disagree, the flake check appkit-sdk
  appkit-sdk-check = callPackage ../pkgs/apple/appkit-sdk/check.nix { };
  # dev only, AppKit's compile and link commands and the bundle pd-rebuild replays them from inside a VM
  appkit-rebuild-recipe = (appkitRebuild self).recipe;
  appkit-dev-bundle = (appkitRebuild self).devBundle;
  asset-catalog-test = callPackage ../pkgs/apple/asset-catalog-test.nix {
    src = ../../src/Tests/asset-catalog;
    inherit (pkgs) lzfse zlib;
  };
  applicationservices = callPackage ../pkgs/apple/applicationservices.nix {
    src = ../../src/Frameworks/ApplicationServices;
  };
  argon-gfx-test = callPackage ../pkgs/apple/argon-gfx-test.nix {
    src = ../../src/Tests/argon-gfx;
  };
  layerwin-test = callPackage ../pkgs/apple/layerwin-test.nix {
    src = ../../src/Tests/layerwin;
  };
  scroller-test = callPackage ../pkgs/apple/scroller-test.nix {
    src = ../../src/Tests/scroller;
  };
  xpcrole-test = callPackage ../pkgs/apple/xpcrole-test.nix {
    src = ../../src/Tests/xpcrole;
  };
  appinstall-test = callPackage ../pkgs/apple/appinstall-test.nix {
    src = ../../src/Tests/appinstall;
  };
  textwrap-test = callPackage ../pkgs/apple/textwrap-test.nix {
    src = ../../src/Tests/textwrap;
  };
  dashstroke-test = callPackage ../pkgs/apple/dashstroke-test.nix {
    src = ../../src/Tests/dashstroke;
  };
  nsgradient-test = callPackage ../pkgs/apple/nsgradient-test.nix {
    src = ../../src/Tests/nsgradient;
  };
  imagefocus-test = callPackage ../pkgs/apple/imagefocus-test.nix {
    src = ../../src/Tests/imagefocus;
  };
  librosetta = callPackage ../pkgs/apple/librosetta.nix {
    src = ../../src/Libraries/libRosetta;
  };
  libmobilegestalt = callPackage ../pkgs/apple/libmobilegestalt.nix {
    src = ../../src/Libraries/libMobileGestalt;
  };
  applesysteminfo = callPackage ../pkgs/apple/applesysteminfo.nix {
    src = ../../src/Frameworks/AppleSystemInfo;
  };
  mobileasset = callPackage ../pkgs/apple/mobileasset.nix {
    src = ../../src/Frameworks/MobileAsset;
  };
  mobiledevice = callPackage ../pkgs/apple/mobiledevice.nix {
    src = ../../src/Frameworks/MobileDevice;
  };
  automationmode = callPackage ../pkgs/apple/automationmode.nix {
    src = ../../src/Frameworks/AutomationMode;
  };
  packagekit = callPackage ../pkgs/apple/packagekit.nix {
    src = ../../src/Frameworks/PackageKit;
  };
  buttonmetrics-test = callPackage ../pkgs/apple/buttonmetrics-test.nix {
    src = ../../src/Tests/buttonmetrics;
  };
  nsalert-test = callPackage ../pkgs/apple/nsalert-test.nix {
    src = ../../src/Tests/nsalert;
  };
  statusitem-test = callPackage ../pkgs/apple/statusitem-test.nix {
    src = ../../src/Tests/statusitem;
  };
  asmjit-test = callPackage ../pkgs/apple/asmjit-test.nix {
    appleSdk = pkgs.appleSdk;
  };
  fluidSoundfont = callPackage ../pkgs/base/fluid-soundfont.nix { };
  audiotoolbox = callPackage ../pkgs/apple/audiotoolbox.nix {
    ffmpegHeaders = pkgs.ffmpeg.dev;
    src = ../../src/Frameworks/AudioToolbox;
    coreAudioSrc = ../../src/Frameworks/CoreAudio;
  };
  javascriptcore = callPackage ../pkgs/apple/javascriptcore.nix {
    src = ../../src/Frameworks/JavaScriptCore;
    quickjsSrc = ../../src/ThirdParty/quickjs;
    appleSdk = pkgs.appleSdk;
  };
  openal = callPackage ../pkgs/apple/openal.nix {
    openal = pkgs.openal;
    ioAudioTypes = ../../src/Kernel/Extensions/Audio/IOAudioFamily/IOAudioTypes.h;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
    appleSdk = pkgs.appleSdk;
  };
  autoconf = callPackage ../pkgs/base/autoconf.nix {
    autoconf = pkgs.autoconf;
    perl = pkgs.perl;
  };
  bison = callPackage ../pkgs/base/bison.nix {
    bison = pkgs.bison;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  bmake = callPackage ../pkgs/base/bmake.nix {
    bmake = pkgs.bmake;
    appleSdk = pkgs.appleSdk;
  };
  bzip2 = callPackage ../pkgs/base/bzip2.nix {
    bzip2 = pkgs.bzip2;
    appleSdk = pkgs.appleSdk;
  };
  libbz2Dylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libbz2-dylib";
    inherit (pkgs.bzip2) version;
    static = self.bzip2;
    archive = "libbz2.a";
    installName = "/usr/lib/libbz2.1.0.dylib";
    currentVersion = "1.0.8";
    links = [ "libbz2.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  # the Apache Portable Runtime and APR-util, which macOS ships in /usr/lib and apps such as iTerm2 link
  apr = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-apr";
    version = pkgs.apr.version;
    src = pkgs.apr.src;
    # configure cannot run its probes when cross compiling, these are the answers for xnu
    preConfigureExtra = ''
      export ac_cv_file__dev_zero=yes ac_cv_func_setpgrp_void=yes ac_cv_struct_rlimit=yes
      export apr_cv_process_shared_works=yes apr_cv_mutex_robust_shared=no apr_cv_mutex_recursive=yes
      export apr_cv_tcp_nodelay_with_cork=no apr_cv_accept4=no apr_cv_dup3=no apr_cv_epoll=no
      export apr_cv_epoll_create1=no apr_cv_sock_cloexec=no apr_cv_gai_addrconfig=no
      export ac_cv_sizeof_struct_iovec=16 ac_cv_sizeof_pid_t=4 ac_cv_sizeof_ssize_t=8
      export ac_cv_sizeof_size_t=8 ac_cv_sizeof_off_t=8 ac_cv_sizeof_ino_t=8
      # xnu's strerror_r is the POSIX one, returning int
      export ac_cv_strerror_r_rc_int=yes
    '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  aprutil = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-aprutil";
    version = pkgs.aprutil.version;
    src = pkgs.aprutil.src;
    deps = [ self.apr self.expat ];
    # apr-1-config and APR's installed libtool hand back the compiler wrapper from APR's own build directory,
    # which is gone by now, so put this build's wrapper at that path
    preConfigureExtra = ''
      export CPP="$CC -E"
      mkdir -p /build/apr-${pkgs.apr.version}/.pd-cc
      ln -sf "$CC" /build/apr-${pkgs.apr.version}/.pd-cc/cc
    '';
    configureFlags = [
      "--with-apr=${self.apr}"
      "--with-expat=${self.expat}"
      "--without-crypto" "--without-openssl" "--without-nss" "--without-commoncrypto"
      "--with-dbm=sdbm" "--without-gdbm" "--without-ndbm" "--without-berkeley-db"
      "--without-pgsql" "--without-mysql" "--without-sqlite2" "--without-sqlite3"
      "--without-oracle" "--without-freetds" "--without-odbc" "--without-ldap" "--without-iconv"
    ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libexpatDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libexpat-dylib";
    version = pkgs.expat.version;
    static = self.expatExported;
    archive = "libexpat.a";
    installName = "/usr/lib/libexpat.1.dylib";
    compatVersion = "7.0.0";
    currentVersion = "8.0.0";
    links = [ "libexpat.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libaprDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libapr-dylib";
    version = pkgs.apr.version;
    static = self.apr;
    archive = "libapr-1.a";
    installName = "/usr/lib/libapr-1.0.dylib";
    compatVersion = "5.0.0";
    currentVersion = "5.7.0";
    links = [ "libapr-1.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libaprutilDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libaprutil-dylib";
    version = pkgs.aprutil.version;
    static = self.aprutil;
    archive = "libaprutil-1.a";
    installName = "/usr/lib/libaprutil-1.0.dylib";
    compatVersion = "4.0.0";
    currentVersion = "4.6.0";
    links = [ "libaprutil-1.dylib" ];
    needs = [
      { dir = "${self.libaprDylib}/usr/lib"; name = "apr-1.0"; }
      { dir = "${self.libexpatDylib}/usr/lib"; name = "expat.1"; }
    ];
    appleSdk = pkgs.appleSdk;
  };
  libsqlite3Dylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libsqlite3-dylib";
    version = pkgs.sqlite.version;
    static = self.sqlite;
    archive = "libsqlite3.a";
    installName = "/usr/lib/libsqlite3.dylib";
    compatVersion = "9.0.0";
    currentVersion = "9.6.0";
    links = [  ];
    appleSdk = pkgs.appleSdk;
  };
  libffiDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libffi-dylib";
    version = pkgs.libffiReal.version;
    static = self.libffi;
    archive = "libffi.a";
    installName = "/usr/lib/libffi.dylib";
    compatVersion = "1.0.0";
    currentVersion = "1.0.0";
    links = [  ];
    appleSdk = pkgs.appleSdk;
  };
  libncursesDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libncurses-dylib";
    version = pkgs.ncurses.version;
    static = self.ncurses;
    archive = "libncursesw.a";
    installName = "/usr/lib/libncurses.5.4.dylib";
    compatVersion = "5.4.0";
    currentVersion = "5.4.0";
    links = [ "libncurses.dylib" ];
    aliasSuffix = "$NCURSES60";
    appleSdk = pkgs.appleSdk;
  };
  libpanelDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libpanel-dylib";
    version = pkgs.ncurses.version;
    static = self.ncurses;
    archive = "libpanelw.a";
    installName = "/usr/lib/libpanel.5.4.dylib";
    compatVersion = "5.4.0";
    currentVersion = "5.4.0";
    links = [ "libpanel.dylib" ];
    needs = [ { dir = "${self.libncursesDylib}/usr/lib"; name = "ncurses"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libformDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libform-dylib";
    version = pkgs.ncurses.version;
    static = self.ncurses;
    archive = "libformw.a";
    installName = "/usr/lib/libform.5.4.dylib";
    compatVersion = "5.4.0";
    currentVersion = "5.4.0";
    links = [ "libform.dylib" ];
    needs = [ { dir = "${self.libncursesDylib}/usr/lib"; name = "ncurses"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libutilDylib = callPackage ../pkgs/base/libutil-dylib.nix {
    src = ../../src/Userspace/CLI/Disk/gpt/compat;
    appleSdk = pkgs.appleSdk;
  };
  liblzmaDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-liblzma-dylib";
    version = pkgs.xz.version;
    static = self.xz;
    archive = "liblzma.a";
    installName = "/usr/lib/liblzma.5.dylib";
    compatVersion = "6.0.0";
    currentVersion = "6.3.0";
    links = [ "liblzma.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libxml2Dylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libxml2-dylib";
    version = pkgs.libxml2.version;
    static = self.libxml2;
    archive = "libxml2.a";
    installName = "/usr/lib/libxml2.2.dylib";
    compatVersion = "10.0.0";
    currentVersion = "10.9.0";
    links = [ "libxml2.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  pcreStatic = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-pcre";
    version = pkgs.pcre.version;
    src = pkgs.pcre.src;
    configureFlags = [ "--enable-utf8" "--enable-unicode-properties" "--disable-cpp" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libpcreDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libpcre-dylib";
    version = pkgs.pcre.version;
    static = self.pcreStatic;
    archive = "libpcre.a";
    installName = "/usr/lib/libpcre.0.dylib";
    compatVersion = "1.0.0";
    currentVersion = "1.1.0";
    links = [ "libpcre.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  # LibreSSL 3.3.6 is what macOS ships at libcrypto.46 and libssl.48, its openssl and other tools use the
  # interfaces later releases dropped
  libresslStatic = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libressl";
    version = "3.3.6";
    src = pkgs.fetchurl {
      url = "https://ftp.openbsd.org/pub/OpenBSD/LibreSSL/libressl-3.3.6.tar.gz";
      hash = "sha256-PyiEk2XhGQ2yuvkBT/loYBLCWxym34s6CF94niT+S5o=";
    };
    configureFlags = [ "--disable-tests" "--disable-hardening" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libcryptoDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libcrypto-dylib";
    version = "3.3.6";
    static = self.libresslStatic;
    archive = "libcrypto.a";
    installName = "/usr/lib/libcrypto.46.dylib";
    compatVersion = "47.0.0";
    currentVersion = "47.2.0";
    links = [ "libcrypto.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libsslDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libssl-dylib";
    version = "3.3.6";
    static = self.libresslStatic;
    archive = "libssl.a";
    installName = "/usr/lib/libssl.48.dylib";
    compatVersion = "49.0.0";
    currentVersion = "49.2.0";
    links = [ "libssl.dylib" ];
    needs = [ { dir = "${self.libcryptoDylib}/usr/lib"; name = "crypto"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libeditStatic = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libedit-static";
    inherit (pkgs.libedit) version src;
    deps = [ self.ncurses ];
    configureFlags = [ "--disable-examples" "--disable-nls" ];
    preConfigureExtra = ''export CFLAGS="$CFLAGS -I${self.ncurses}/include/ncursesw"'';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libeditDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libedit-dylib";
    inherit (pkgs.libedit) version;
    static = self.libeditStatic;
    archive = "libedit.a";
    installName = "/usr/lib/libedit.3.dylib";
    compatVersion = "2.0.0";
    currentVersion = "3.0.0";
    links = [ "libedit.dylib" ];
    needs = [ { dir = "${self.libncursesDylib}/usr/lib"; name = "ncurses"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libxarStatic = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xar-static";
    inherit (pkgs.xar) version;
    # the library lives in the xar/ subdirectory of the Apple xar source, patched as nixpkgs does
    src = pkgs.runCommand "xar-src-${pkgs.xar.version}" { } ''
      cp -R ${pkgs.applyPatches { inherit (pkgs.xar) src patches; patchFlags = [ "-p1" ]; }}/xar $out
      chmod -R u+w $out
    '';
    deps = [ self.libxml2 self.openssl self.zlib self.bzip2 ];
    nativeDeps = [ pkgs.autoconf pkgs.automake pkgs.libtool ];
    configureFlags = [ "--without-lzma" ];
    preConfigureExtra = ''
      autoreconf -fi
      # its configure resets CFLAGS, so the include paths go through the compiler wrapper
      sed -i 's|-Qunused-arguments|-Qunused-arguments -DHAVE_GETATTRLIST -DHAVE_SETATTRLIST -include unistd.h -I${self.libxml2}/include/libxml2 -I${self.openssl}/include -I${self.zlib}/include -I${self.bzip2}/include|' .pd-cc/cc
    '';
    # the command's object and the licence, for the xar command linked against the dylib
    postInstallExtra = ''
      install -Dm644 src/xar.o $out/share/xar/xar.o
      install -Dm644 LICENSE $out/share/xar/LICENSE
    '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xarTool = callPackage ../pkgs/base/xar-tool.nix {
    inherit (pkgs.xar) version;
    xarStatic = self.libxarStatic;
    xarDylib = self.libxarDylib;
    appleSdk = pkgs.appleSdk;
  };
  libxarDylib = callPackage ../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libxar-dylib";
    inherit (pkgs.xar) version;
    static = self.libxarStatic;
    archive = "libxar.a";
    installName = "/usr/lib/libxar.1.dylib";
    currentVersion = "1.0.0";
    links = [ "libxar.dylib" ];
    # libxml2 and the digests are linked in statically, only the xar API is exported
    exported = [ "_xar_*" ];
    needs = [
      { dir = "${self.libxml2}/lib"; name = "xml2"; }
      { dir = "${self.openssl}/lib"; name = "crypto"; }
      { dir = "${self.libzDylib}/usr/lib"; name = "z"; }
      { dir = "${self.libbz2Dylib}/usr/lib"; name = "bz2"; }
    ];
    appleSdk = pkgs.appleSdk;
  };
  cabextract = callPackage ../pkgs/base/cabextract.nix {
    cabextract = pkgs.cabextract;
    appleSdk = pkgs.appleSdk;
  };
  cairoGobject = callPackage ../pkgs/gtk/cairo-gobject.nix {
    cairoReal = pkgs.cairo;
    appleSdk = pkgs.appleSdk;
  };
  calculator = callPackage ../pkgs/apps/calculator.nix {
    src = ../../src/Userspace/Argon/Calculator;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
  };
  camtest = callPackage ../pkgs/apps/camtest.nix {
    src = ../../src/Tools/camtest;
    appleSdk = pkgs.appleSdk;
  };
  carbon = callPackage ../pkgs/apple/carbon.nix {
    src = ../../src/Frameworks/Carbon;
  };
  certificates-bundle = callPackage ../pkgs/apple/certificates-bundle.nix {
    src = ../../src/Libraries/Security/certificates;
    openssl = pkgs.openssl;
  };
  cg-ff-tests = callPackage ../pkgs/apple/cg-ff-tests.nix {
    src = ../../src/Tests/cg-ff;
  };
  o2gles-tests = callPackage ../pkgs/apple/o2gles-tests.nix {
    src = ../../src/Tests/o2gles;
  };
  cg-screen-demo = callPackage ../pkgs/apps/cg-screen-demo.nix {
    src = ../../src/Userspace/Tests/cg-screen-demo;
    appleSdk = pkgs.appleSdk;
  };
  cocoa = callPackage ../pkgs/apple/cocoa.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    src = ../../src/Frameworks/Cocoa;
  };
  coreaudiod = callPackage ../pkgs/apple/coreaudiod.nix { };
  crashreporterd = callPackage ../pkgs/apple/crashreporterd.nix { };
  crashtest = callPackage ../pkgs/apple/crashtest.nix { };
  coredata = callPackage ../pkgs/apple/coredata.nix {
    src = ../../src/Frameworks/CoreData;
    appleSdk = pkgs.appleSdk;
  };
  corefoundation = callPackage ../pkgs/apple/corefoundation.nix {
    src = "${self.coreFoundationSource}/src/Frameworks/CoreFoundation";
    pdCompatInclude = "${self.coreFoundationSource}/src/Libraries/libSystem/libc/pd-compat-include";
    foundationSrc = "${self.foundationSource}/src/Frameworks/Foundation";
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  coregraphics = callPackage ../pkgs/apple/coregraphics.nix {
    src = ../../src/Frameworks/CoreGraphics;
    appleSdk = pkgs.appleSdk;
  };
  coreservices = callPackage ../pkgs/apple/coreservices.nix {
    src = self.coreServicesSource;
    appleSdk = pkgs.appleSdk;
  };
  coretext = callPackage ../pkgs/apple/coretext.nix {
    freetype = self.freetype2;
    harfbuzz = self.harfbuzzNoxBuild;
    src = ../../src/Frameworks/CoreText;
    appleSdk = pkgs.appleSdk;
  };
  corevideo = callPackage ../pkgs/apple/corevideo.nix {
    src = ../../src/Frameworks/CoreVideo;
    appleSdk = pkgs.appleSdk;
  };
  curl = callPackage ../pkgs/base/curl.nix {
    curl = pkgs.curl;
    appleSdk = pkgs.appleSdk;
  };
  dock = callPackage ../pkgs/apps/dock.nix {
    librsvg = pkgs.librsvg;
    desktopPictures = pkgs.callPackage ../pkgs/apps/desktop-pictures.nix { };
    libjpeg = pkgs.libjpeg;
    src = ../../src/Userspace/Argon/Dock;
    appleSdk = pkgs.appleSdk;
  };
  dxvk = callPackage ../pkgs/apps/dxvk.nix {
    dxvk = if pkgs.stdenv.hostPlatform.isx86 then pkgs.dxvk else pkgs.pkgsCross.gnu64.dxvk;
  };
  e2fsprogs = callPackage ../pkgs/base/e2fsprogs.nix {
    e2fsprogs = pkgs.e2fsprogs;
    appleSdk = pkgs.appleSdk;
  };
  elfaot = callPackage ../pkgs/apple/elfaot.nix { };
  elfaotDarwin = callPackage ../pkgs/apple/elfaot-darwin.nix {
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  elftrans = callPackage ../pkgs/apple/elftrans.nix {
    appleSdk = pkgs.appleSdk;
  };
  elftrans-stage = callPackage ../pkgs/apple/elftrans-stage.nix {
    e2fsprogs = pkgs.e2fsprogs;
  };
  epollShim = callPackage ../pkgs/wayland/pd-epoll-shim.nix {
    src = ../../src/Libraries/pd-epoll-shim;
    appleSdk = pkgs.appleSdk;
  };
  expat = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-expat";
    version = pkgs.expat.version;
    src = pkgs.expat.src;
    configureFlags = [
                    "--without-docbook"
                    "--without-examples"
                    "--without-tests"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  # the same expat with its API left visible: a static-only build hides every symbol, and only a shared build
  # marks the API default again, so a dylib made from the plain archive exported nothing
  expatExported = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-expat-exported";
    version = pkgs.expat.version;
    src = pkgs.expat.src;
    configureFlags = [ "--without-docbook" "--without-examples" "--without-tests" ];
    preConfigureExtra = ''
      export CPPFLAGS="$CPPFLAGS -DXML_ENABLE_VISIBILITY=1"
    '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  fastfetch = callPackage ../pkgs/apps/fastfetch.nix {
    fastfetch = pkgs.fastfetch;
    openglFramework = self.openglFrameworkBuild;
    glu = self.gluBuild;
    libX11 = self.libX11SharedBuild;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    mesa = self.mesaBuild;
    appleSdk = pkgs.appleSdk;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  fcft = callPackage ../pkgs/wayland/fcft.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    freetype = self.freetype2;
    harfbuzz = self.harfbuzzNoxBuild;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  fex-wow64 = callPackage ../pkgs/apps/fex-wow64.nix {
    mingwAarch64Cc = self.mingwAarch64.cc;
    mingwAarch64Pthreads = self.mingwAarch64.pthreads;
    mingwArm64ecSysroot = self.mingwAarch64.arm64ecSysroot;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  file = callPackage ../pkgs/base/file.nix {
    file = pkgs.file;
    appleSdk = pkgs.appleSdk;
  };
  finder = callPackage ../pkgs/apps/finder.nix {
    librsvg = pkgs.librsvg;
    src = ../../src/Userspace/Argon/Finder;
    appleSdk = pkgs.appleSdk;
  };
  flex = callPackage ../pkgs/base/flex.nix {
    flex = pkgs.flex;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  foot = callPackage ../pkgs/wayland/foot.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    xkbcommon = self.xkbcommonNoxBuild;
    freetype = self.freetype2;
    harfbuzz = self.harfbuzzNoxBuild;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  framework-compat = callPackage ../pkgs/apple/framework-compat.nix {
    compatSrc = ../../src/Libraries/FrameworkCompat;
  };
  tcl = callPackage ../pkgs/apple/tcl.nix { };
  frameworks-ff-tests = callPackage ../pkgs/apple/frameworks-ff-tests.nix {
    src = ../../src/Tests/frameworks-ff;
  };
  gettext = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
    pname = "puredarwin-gettext";
    version = pkgs.gettext.version;
    src = pkgs.gettext.src;
    deps = [ self.libiconv ];
    preConfigureExtra = ''
                    cd gettext-runtime
                  '';
    configureFlags = [
                    "--with-included-libintl"
                    "--with-libiconv-prefix=${self.libiconv}"
                    "--disable-java"
                    "--disable-csharp"
                    "--disable-libasprintf"
                    "--disable-rpath"
                    "--disable-dependency-tracking"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  git = callPackage ../pkgs/base/git.nix {
    git = pkgs.git;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  glib-networking = callPackage ../pkgs/gtk/glib-networking.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNetworking = pkgs.glib-networking;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  gnum4 = callPackage ../pkgs/base/gnum4.nix {
    gnum4 = pkgs.gnum4;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  gnumake = callPackage ../pkgs/base/gnumake.nix {
    gnumake = pkgs.gnumake;
    appleSdk = pkgs.appleSdk;
  };
  htop = callPackage ../pkgs/base/htop.nix {
    htop = pkgs.htop;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gnumake = pkgs.gnumake;
    ncurses = self.ncurses;
    corefoundation = self.corefoundation;
    iokit = self.iokit;
  };
  i3statusShim = callPackage ../pkgs/x11/i3status-shim.nix { };
  iceauth = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-iceauth";
    version = "1.0.11";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/iceauth-1.0.11.tar.xz";
                    sha256 = "sha256-nWM88NTR2Y4+8C0YZgNylYtgpnAW6Kcs0ECTqNj41Ok=";
                  };
    deps = [ pkgs.xorgproto self.libX11 self.libICE ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  icu = callPackage ../pkgs/apple/icucore.nix {
    icuSrc = pkgs.icu.src;
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
  };
  appinstall = callPackage ../pkgs/apps/appinstall.nix {
    src = ../../src/Userspace/Argon/AppInstall;
    appleSdk = pkgs.appleSdk;
    fetchFromGitHub = pkgs.fetchFromGitHub;
  };
  installer = callPackage ../pkgs/apps/installer.nix {
    src = ../../src/Userspace/Argon/Installer;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
  };
  iokit = callPackage ../pkgs/apple/iokit.nix {
    appleSdk = pkgs.appleSdk;
  };
  iomediacheck = callPackage ../pkgs/apple/iomediacheck.nix {
    appleSdk = pkgs.appleSdk;
  };
  dtrace = callPackage ../pkgs/apple/dtrace.nix {
    appleSdk = pkgs.appleSdk;
    libcxxDylib = self.libcxxDylib;
    libzDylib = self.libzDylib;
    bison = pkgs.bison;
    flex = pkgs.flex;
  };
  ioreg = callPackage ../pkgs/apple/ioreg.nix {
    appleSdk = pkgs.appleSdk;
  };
  iosurface = callPackage ../pkgs/apple/iosurface.nix {
    src = ../../src/Frameworks/IOSurface;
  };
  iosurface-tests = callPackage ../pkgs/apple/iosurface-tests.nix {
    src = ../../src/Frameworks/IOSurface/tests;
  };
  launchctl = callPackage ../pkgs/apple/launchctl.nix {
    src = self.libSystemSource;
    appleSdk = pkgs.appleSdk;
  };
  launchd = callPackage ../pkgs/apple/launchd.nix {
    src = self.libSystemSource;
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
  };
  libICE = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libICE";
    version = pkgs.libICE.version;
    src = pkgs.libICE.src;
    deps = [ pkgs.xorgproto pkgs.xtrans ];
    preConfigureExtra = ''
                    export ac_cv_func_arc4random_buf=yes
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libSM = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libSM";
    version = pkgs.libSM.version;
    src = pkgs.libSM.src;
    deps = [ pkgs.xorgproto pkgs.xtrans self.libICE ];
    configureFlags = [
                    "--without-libuuid"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libX11 = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libX11";
    version = pkgs.libX11.version;
    src = pkgs.libX11.src;
    deps = [
                    pkgs.xorgproto
                    pkgs.xtrans
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    configureFlags = [
                    "--disable-specs"
                    "--enable-xlocaledir"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXau = callPackage ../pkgs/x11/xvfb-stub-lib.nix {
    name = "Xau";
    version = pkgs.libxau.version or "1.0.12";
    pcName = "xau";
    pcDescription = "X authorization file management library";
    includeFrom = [ pkgs.libxau pkgs.xorgproto ];
    source = ''
                    void *XauGetBestAuthByAddr(unsigned int family, unsigned int address_length, const char *address, unsigned int number_length, const char *number, int types_length, char **types, const int *type_lengths) { (void)family; (void)address_length; (void)address; (void)number_length; (void)number; (void)types_length; (void)types; (void)type_lengths; return 0; }
                    void *XauReadAuth(const char *auth_file_name) { (void)auth_file_name; return 0; }
                    void XauDisposeAuth(void *auth) { (void)auth; }
                  '';
  };
  libXaw = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXaw";
    version = pkgs.libXaw.version;
    src = pkgs.libXaw.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXmu
                    self.libXpm
                    self.libXt
                    self.libSM
                    self.libICE
                  ];
    preConfigureExtra = ''
                    export CFLAGS="$CFLAGS -include limits.h"
                  '';
    postInstallExtra = ''
                    ln -sf libXaw7.a $out/lib/libXaw.a
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXcomposite = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXcomposite";
    version = pkgs.libXcomposite.version;
    src = pkgs.libXcomposite.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXfixes ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXcursor = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXcursor";
    version = pkgs.libXcursor.version;
    src = pkgs.libXcursor.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXfixes self.libXrender ];
    postInstallExtra = ''
                    mkdir -p .libXcursor-dylib
                    (
                      cd .libXcursor-dylib
                      ${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-ar x "$out/lib/libXcursor.a"
                      ${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-clang \
                        -isysroot "$DARWIN_SDK_ROOT" \
                        -mmacosx-version-min=26.5 \
                        -fuse-ld=${self.nativeLd}/bin/ld \
                        -nostdlib \
                        -dynamiclib \
                        -Wl,-install_name,/lib/libXcursor.1.dylib \
                        -Wl,-compatibility_version,1.0.0 \
                        -Wl,-current_version,1.0.2 \
                        -Wl,-undefined,dynamic_lookup \
                        -L${self.libSystem}/usr/lib \
                        -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${self.libSystem}/usr/lib/system/libdyld.dylib \
                        -o "$out/lib/libXcursor.1.dylib" \
                        ./*.o \
                        -lSystem
                    )
                    ln -sf libXcursor.1.dylib "$out/lib/libXcursor.dylib"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXdamage = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXdamage";
    version = pkgs.libXdamage.version;
    src = pkgs.libXdamage.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXfixes ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXdmcp = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXdmcp";
    version = pkgs.libxdmcp.version;
    src = pkgs.libxdmcp.src;
    deps = [ pkgs.xorgproto ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXext = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXext";
    version = pkgs.libXext.version;
    src = pkgs.libXext.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXau ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXfixes = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXfixes";
    version = pkgs.libXfixes.version;
    src = pkgs.libXfixes.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXfont2 = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXfont2";
    version = pkgs.libxfont_2.version;
    src = pkgs.libxfont_2.src;
    deps = [
                    pkgs.xorgproto
                    pkgs.xtrans
                    self.zlib
                    self.freetype2
                    self.libfontenc
                  ];
    configureFlags = [
                    "--disable-devel-docs"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXft = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXft";
    version = pkgs.libXft.version;
    src = pkgs.libXft.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXrender
                    self.freetype2
                    self.fontconfig
                    self.expat
                  ];
    nativeDeps = [ pkgs.util-macros ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXi = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXi";
    version = pkgs.libXi.version;
    src = pkgs.libXi.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXfixes
                  ];
    configureFlags = [
                    "--disable-malloc0returnsnull"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXmu = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXmu";
    version = pkgs.libXmu.version;
    src = pkgs.libXmu.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXt
                    self.libSM
                    self.libICE
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXpm = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXpm";
    version = pkgs.libXpm.version;
    src = pkgs.libXpm.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXrandr = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXrandr";
    version = pkgs.libXrandr.version;
    src = pkgs.libXrandr.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXrender self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXrender = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXrender";
    version = pkgs.libXrender.version;
    src = pkgs.libXrender.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXres = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXres";
    version = pkgs.libXres.version;
    src = pkgs.libXres.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXt = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXt";
    version = pkgs.libXt.version;
    src = pkgs.libXt.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libICE
                    self.libSM
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libapfsrw = callPackage ../pkgs/apple/libapfsrw.nix {
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  libcroco = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
    pname = "puredarwin-libcroco";
    license = lib.licenses.lgpl2Plus;
    version = "0.6.13";
    src = pkgs.fetchurl {
                    url = "https://download.gnome.org/sources/libcroco/0.6/libcroco-0.6.13.tar.xz";
                    hash = "sha256-dn7CNK56poRpWzpzVUgiSIgTLgY/kttYV1m0IlcGIdQ=";
                  };
    deps = [ self.glib self.libxml2 self.pcre2 self.libffi self.libiconv self.zlib ];
    configureFlags = [ "--disable-Werror" "--disable-Bsymbolic" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcselect = callPackage ../pkgs/apple/libxcselect.nix {
    src = ../../src/Libraries/libxcselect;
    appleSdk = pkgs.appleSdk;
  };
  # PureDarwin's own SDK where the Command Line Tools keep theirs, for xcrun and clang in the guest
  cltSdk = let v = import ../version.nix; in pkgs.runCommand "puredarwin-clt-sdk-${v.version}" {
    meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 lib.licenses.apple-psl20 ];
  } ''
    sdks=$out/Library/Developer/CommandLineTools/SDKs
    mkdir -p $sdks
    cp -RL --no-preserve=mode ${pkgs.appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk $sdks/MacOSX${v.version}.sdk
    ln -s MacOSX${v.version}.sdk $sdks/MacOSX.sdk
    # the guest's ld64 reads no .tbd stubs (it is built without libtapi), so next to each stub goes a link to
    # the library it stands for, which is in the system the SDK is installed on. usr/lib/system is where
    # libSystem's re-exports are looked up
    sdk=$sdks/MacOSX${v.version}.sdk
    for t in $(find $sdk -name '*.tbd'); do
      target=$(sed -n "s/^install-name: *'\(.*\)'.*/\1/p" $t | head -n 1)
      test -n "$target"
      case $t in
        *.framework/*) ln -s "$target" "''${t%.tbd}" ;;
        *) ln -s "$target" "''${t%.tbd}.dylib" ;;
      esac
    done
    rm -rf $sdk/usr/lib/system
    ln -s /usr/lib/system $sdk/usr/lib/system
    cat > $sdks/MacOSX${v.version}.sdk/SDKSettings.json <<EOF
    {"CanonicalName":"macosx${v.version}","DisplayName":"macOS ${v.version}","Version":"${v.version}","MaximumDeploymentTarget":"${v.version}.99","DefaultDeploymentTarget":"${v.version}","IsBaseSDK":"YES","ProductBuildVersion":"${v.build}"}
    EOF
  '';
  libcxxDylib = callPackage ../pkgs/apple/libcxx-dylib.nix {
    src = self.libcxxDylibSource;
    appleSdk = pkgs.appleSdk;
  };
  libcxxTest = callPackage ../pkgs/apple/libcxx-test.nix {
    appleSdk = pkgs.appleSdk;
  };
  libcxxabiDylib = callPackage ../pkgs/apple/libcxxabi-dylib.nix {
    src = self.libcxxDylibSource;
    appleSdk = pkgs.appleSdk;
  };
  libdrmVirtgpu = callPackage ../pkgs/gpu/libdrm-virtgpu.nix {
    libdrmSrc = pkgs.libdrm.src;
    vulkanHeaders = pkgs.vulkan-headers;
  };
  vdrmsmoke = callPackage ../pkgs/gpu/vdrmsmoke.nix {
    libdrmSrc = pkgs.libdrm.src;
  };
  libelf = callPackage ../pkgs/gpu/elftoolchain-libelf.nix {
    appleSdk = pkgs.appleSdk;
    gnum4 = pkgs.gnum4;
  };
  libev = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libev";
    version = pkgs.libev.version;
    src = pkgs.libev.src;
    preConfigureExtra = ''
                    export ac_cv_func_poll=yes
                    export ac_cv_func_select=yes
                    export ac_cv_header_poll_h=yes
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libffi = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libffi";
    version = pkgs.libffiReal.version;
    src = pkgs.libffiReal.src;
    configureFlags = [
                    "--disable-docs"
                    "--disable-multi-os-directory"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libfontenc = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libfontenc";
    version = pkgs.libfontenc.version;
    src = pkgs.libfontenc.src;
    deps = [ pkgs.xorgproto self.zlib ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libgbm = callPackage ../pkgs/x11/libgbm.nix {
    appleSdk = pkgs.appleSdk;
  };
  libobjc = callPackage ../pkgs/apple/libobjc.nix {
    src = self.objcSource;
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
  };
  librsvg = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
    pname = "puredarwin-librsvg";
    version = "2.40.21";
    src = pkgs.fetchurl {
                    url = "https://download.gnome.org/sources/librsvg/2.40/librsvg-2.40.21.tar.xz";
                    hash = "sha256-92KJBfHK2oTofisUiD7VfYCU3KMoHVvLJOzkJ56akro=";
                  };
    deps = [
                    self.glib self.gdkPixbuf self.cairo self.cairoGobject self.pango
                    self.libxml2 self.libcroco self.libpng self.freetype2 self.fontconfig
                    self.fribidi self.harfbuzz self.expat self.pcre2 self.libffi
                    self.libiconv self.zlib self.pixman
                  ];
    preConfigureExtra = ''
                    # libxml2 installs under include/libxml2/libxml, and the deps
                    # mapping only contributes the include/ level.
                    export CFLAGS="$CFLAGS -I${self.libxml2}/include/libxml2"
                    export CFLAGS="$CFLAGS -include libxml/parser.h"
                    export CFLAGS="$CFLAGS -Wno-incompatible-function-pointer-types"
                    export ac_cv_path_GDK_PIXBUF_QUERYLOADERS="$(command -v true)"
                  '';
    configureFlags = [
                    "--disable-introspection"
                    "--disable-tools"
                    "--enable-pixbuf-loader"
                    "--disable-Bsymbolic"
                  ];
    postInstallExtra = ''
                    nested=$(find "$out/nix" -type d -name loaders 2>/dev/null | head -1)
                    if [ -n "$nested" ]; then
                      mkdir -p "$out/lib/gdk-pixbuf-2.0/2.10.0/loaders"
                      cp -a "$nested"/. "$out/lib/gdk-pixbuf-2.0/2.10.0/loaders/"
                      rm -rf "$out/nix"
                    fi
                    for so in "$out"/lib/gdk-pixbuf-2.0/2.10.0/loaders/*.so; do
                      [ -e "$so" ] || continue
                      ${self.nativeMesonToolsDir}/bin/install_name_tool \
                        -change //lib/librsvg-2.2.dylib /lib/librsvg-2.2.dylib "$so"
                    done
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb";
    version = pkgs.libxcb.version;
    src = pkgs.libxcb.src;
    deps = [
                    pkgs.xorgproto
                    self.libXau
                    self.libXdmcp
                  ];
    nativeDeps = [
                    pkgs.python3
                    pkgs.xcb-proto
                  ];
    configureFlags = [
                    "--disable-devel-docs"
                  ];
    preConfigureExtra = ''
                    export PYTHONPATH="${pkgs.xcb-proto}/${pkgs.python3.sitePackages}:$PYTHONPATH"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-image = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-image";
    version = pkgs.libxcb-image.version;
    src = pkgs.libxcb-image.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util self.libxcb-render-util ];
    postPatchExtra = ''
                    sed -i 's/^SUBDIRS = image test/SUBDIRS = image/' Makefile.in
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-keysyms = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-keysyms";
    version = pkgs.libxcb-keysyms.version;
    src = pkgs.libxcb-keysyms.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-render-util = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-render-util";
    version = pkgs.libxcb-render-util.version;
    src = pkgs.libxcb-render-util.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-util = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-util";
    version = pkgs.libxcb-util.version;
    src = pkgs.libxcb-util.src;
    deps = [ pkgs.xorgproto self.libxcb ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcbcursor = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-cursor";
    version = pkgs.libxcb-cursor.version;
    src = pkgs.libxcb-cursor.src;
    deps = [
                    pkgs.xorgproto
                    self.libxcb
                    self.libxcb-util
                    self.libxcb-keysyms
                    self.libxcb-image
                    self.libxcb-render-util
                  ];
    nativeDeps = [ pkgs.m4 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxkbfile = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxkbfile";
    version = pkgs.libxkbfile.version;
    src = pkgs.libxkbfile.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  localeData = callPackage ../pkgs/base/locale-data.nix {
    bison = pkgs.bison;
    flex = pkgs.flex;
  };
  # pdaccounts.c as /usr/lib/libpdaccounts.dylib, the dslocal password check sshd shares with loginwindow
  libpdaccounts = callPackage ../pkgs/apps/libpdaccounts.nix {
    src = ../../src/Userspace/Argon/loginwindow;
    appleSdk = pkgs.appleSdk;
  };
  loginwindow = callPackage ../pkgs/apps/loginwindow.nix {
    src = ../../src/Userspace/Argon/loginwindow;
    appleSdk = pkgs.appleSdk;
  };
  # the fingerprint service and its reader backends, tested on the build host
  fingerprintd = callPackage ../pkgs/apps/fingerprintd.nix {
    src = ../../src/Userspace/Daemons/fingerprintd;
    appleSdk = pkgs.appleSdk;
    ldid = pkgs.ldid;
    openssl = pkgs.openssl;
    clang = pkgs.clang;
  };
  menubar = callPackage ../pkgs/apps/menubar.nix {
    librsvg = pkgs.librsvg;
    src = ../../src/Userspace/Argon/MenuBar;
    appleSdk = pkgs.appleSdk;
  };
  metal-apple-samples = callPackage ../pkgs/gpu/metal-apple-samples.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    unzip = pkgs.unzip;
  };
  metalObjc = callPackage ../pkgs/gpu/metal-objc-pd.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    vulkanHeaders = pkgs.vulkan-headers;
  };
  minibrowser-app = callPackage ../pkgs/apps/minibrowser-app.nix { };
  mps = callPackage ../pkgs/gpu/mps.nix {
    src = ../../src/Frameworks/MetalPerformanceShaders;
  };
  msdosCmds = callPackage ../pkgs/apple/msdos-cmds.nix {
    appleSdk = pkgs.appleSdk;
  };
  mslc = callPackage ../pkgs/gpu/mslc.nix { };
  mslc-pd = callPackage ../pkgs/gpu/mslc-pd.nix {
    clangHeaders = pkgs.llvmPackages_21.clang-unwrapped;
  };
  sudo = callPackage ../pkgs/base/sudo.nix {
    sudo = pkgs.sudo;
    appleSdk = pkgs.appleSdk;
  };
  stty = callPackage ../pkgs/base/stty.nix {
    appleSdk = pkgs.appleSdk;
  };
  less = callPackage ../pkgs/base/less.nix {
    less = pkgs.less;
    appleSdk = pkgs.appleSdk;
  };
  vim = callPackage ../pkgs/base/vim.nix {
    vim = pkgs.vim;
    appleSdk = pkgs.appleSdk;
  };
  nano = callPackage ../pkgs/base/nano.nix {
    nano = pkgs.nano;
    appleSdk = pkgs.appleSdk;
  };
  # libdrm null on purpose: callPackage would fill it from scope and give the default build the drm backend,
  # only neuwldDrm and neuswcDrm below are meant to have it
  neuwld = callPackage ../pkgs/wayland/neuwld.nix {
    libdrm = null;
    freetype = self.freetype2;
    mesaNox = self.mesa;
    src = ../../src/ThirdParty/neuwld;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  # neuwld and neuswc on a kms node (PDDRMvirtio's card0) through PD's libdrm
  neuwldDrm = self.neuwld.override { libdrm = self.libdrm; };
  neuswcDrm = self.neuswc.override { libdrm = self.libdrm; neuwld = self.neuwldDrm; };
  nvidia580 = callPackage ../pkgs/gpu/nvidia-580.nix { };
  nvidiaDrmSrc = callPackage ../pkgs/gpu/nvidia-drm-src.nix { };
  nvidiaUvmSrc = callPackage ../pkgs/gpu/nvidia-uvm-src.nix { };
  nvidiaLinuxRoot = callPackage ../pkgs/gpu/nvidia-linux-root.nix {
    linuxPkgs = pkgs;
    libxcb = pkgs.libxcb;
      vulkan-tools = pkgs.vulkan-tools;
    virglrenderer = pkgs.virglrenderer.overrideAttrs (o: {
      patches = (o.patches or [ ]) ++ [ ../pkgs/gpu/virglrenderer-host-pointer.patch ];
    });
    vulkan-loader = pkgs.vulkan-loader;
  };
  objcTest = callPackage ../pkgs/apple/objc-test.nix {
    appleSdk = pkgs.appleSdk;
  };
  onyx2d = callPackage ../pkgs/apple/onyx2d.nix {
    src = ../../src/Frameworks/Onyx2D;
    appleSdk = pkgs.appleSdk;
  };
  openssh = callPackage ../pkgs/base/openssh.nix {
    openssh = pkgs.openssh;
    appleSdk = pkgs.appleSdk;
  };
  openssl = callPackage ../pkgs/base/openssl.nix {
    openssl = pkgs.openssl;
    appleSdk = pkgs.appleSdk;
    perl = pkgs.perl;
  };
  pcmplay = callPackage ../pkgs/apple/pcmplay.nix {
    src = ../../src/Userspace/Tests/pcmplay;
  };
  pcre2 = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-pcre2";
    version = pkgs.pcre2.version;
    src = pkgs.pcre2.src;
    configureFlags = [
                    "--disable-pcre2-16"
                    "--disable-pcre2-32"
                    "--disable-jit"
                    "--disable-pcre2grep-jit"
                    "--disable-pcre2grep-callout"
                    "--disable-pcre2grep-callout-fork"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  pd-metal-surface = callPackage ../pkgs/gpu/pd-metal-surface.nix {
    vulkanHeaders = pkgs.vulkan-headers;
  };
  pdbless = callPackage ../pkgs/base/pdbless.nix {
    appleSdk = pkgs.appleSdk;
  };
  pmset = callPackage ../pkgs/base/pmset.nix {
    appleSdk = pkgs.appleSdk;
  };
  plutil = callPackage ../pkgs/base/plutil.nix {
    appleSdk = pkgs.appleSdk;
  };
  defaults = callPackage ../pkgs/base/defaults.nix {
    appleSdk = pkgs.appleSdk;
  };
  top = callPackage ../pkgs/base/top.nix {
    ncurses = self.ncurses;
    libutilDylib = self.libutilDylib;
    appleSdk = pkgs.appleSdk;
  };
  plisttools = callPackage ../pkgs/base/plisttools.nix {
    appleSdk = pkgs.appleSdk;
  };
  pddecor = callPackage ../pkgs/apps/pddecor.nix {
    waylandScanner = pkgs.wayland-scanner;
    src = ../../src/Userspace/Argon/pddecor;
    protocol = ../../src/ThirdParty/neuswc/protocol/pd-decoration-v1.xml;
    appleSdk = pkgs.appleSdk;
  };
  pdgltri = callPackage ../pkgs/gpu/pdgltri.nix {
    mesa = self.mesaDefaultBuild;
    appleSdk = pkgs.appleSdk;
  };
  pdnvprobe = callPackage ../pkgs/gpu/pdnvprobe.nix {
    appleSdk = pkgs.appleSdk;
  };
  pdnvvk = callPackage ../pkgs/gpu/pdnvvk.nix { };
  displaymode = callPackage ../pkgs/apps/displaymode.nix {
    src = ../../src/Userspace/CLI/System/displaymode;
    appleSdk = pkgs.appleSdk;
  };
  pdres = callPackage ../pkgs/apps/pdres.nix {
    src = ../../src/Userspace/CLI/System/pdres;
    appleSdk = pkgs.appleSdk;
  };
  pdsurface = callPackage ../pkgs/x11/pdsurface.nix {
    appleSdk = pkgs.appleSdk;
  };
  perl = callPackage ../pkgs/base/perl.nix {
    perl = pkgs.perl;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  pkgconf = callPackage ../pkgs/base/pkgconf.nix {
    pkgconf = pkgs.pkgconf-unwrapped;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    gnumake = pkgs.gnumake;
      automake = pkgs.automake;
  };
  protocolBuffer = callPackage ../pkgs/apple/protocolbuffer.nix {
    src = "${self.protocolBufferSource}/src/Libraries/ProtocolBuffer";
    appleSdk = pkgs.appleSdk;
  };
  python = callPackage ../pkgs/base/python.nix {
    python3 = pkgs.python3;
    # _ssl and _hashlib refuse an OpenSSL built without OPENSSL_THREADS
    openssl = self.opensslThreads;
    libedit = self.libeditStatic;
    systemConfigurationInclude = ../../src/Libraries/SystemConfiguration/include;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  quartzcore = callPackage ../pkgs/apple/quartzcore.nix {
    src = ../../src/Frameworks/QuartzCore;
    appleSdk = pkgs.appleSdk;
  };
  security = callPackage ../pkgs/apple/security.nix {
    mkPureDarwinBuild = self.mkPureDarwin;
    openssl = self.opensslThreadsBuild;
    perl = pkgs.perl;
    src = self.securitySource;
  };
  settings = callPackage ../pkgs/apps/settings.nix {
    librsvg = pkgs.librsvg;
    src = ../../src/Userspace/Argon/Settings;
    appleSdk = pkgs.appleSdk;
  };
  shared-mime-info = callPackage ../pkgs/base/shared-mime-info.nix {
    shared-mime-info = pkgs.shared-mime-info;
  };
  shim = callPackage ../pkgs/boot/shim.nix { };
  shimIa32 = callPackage ../pkgs/boot/shim-ia32.nix { };
  spirvCross = callPackage ../pkgs/gpu/spirv-cross-pd.nix { };
  startup-notification = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-startup-notification";
    version = pkgs.libstartup_notification.version;
    src = pkgs.libstartup_notification.src;
    deps = [ pkgs.xorgproto self.libX11 self.libxcb self.libxcb-util ];
    configureFlags = [
                    "--x-includes=${lib.getDev self.libX11}/include"
                    "--x-libraries=${self.libX11}/lib"
                  ];
    preConfigureExtra = ''
                    export lf_cv_sane_realloc=yes
                  '';
    postPatchExtra = ''
                    sed -i 's/^SUBDIRS=libsn test doc/SUBDIRS=libsn/' Makefile.in
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  sway = callPackage ../pkgs/wayland/sway.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    freetype = self.freetype2;
    xcb = self.libxcb;
    src = ../../src/ThirdParty/sway;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  swiftRuntime = callPackage ../pkgs/apple/swift-runtime.nix {
    overlaySrc = ../../src/Libraries/SwiftOverlays;
    objcApinotes = ../../src/Libraries/objc4/runtime/Module/ObjectiveC.apinotes;
    dispatchModulemap = ../../src/Libraries/libSystem/libdispatch/dispatch/darwin/module.modulemap;
    cfModulemap = ../../src/Frameworks/CoreFoundation/Base.subproj/module.modulemap;
    combineSrc = ../../src/Frameworks/Combine;
    appleSdk = pkgs.appleSdk;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  swiftFoundation = callPackage ../pkgs/apple/swift-foundation.nix {
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
    python3 = pkgs.python3;
  };
  swiftTests = callPackage ../pkgs/apple/swift-tests.nix {
    testSrc = ../../src/Tests/Swift;
  };
  swiftuiSamples = callPackage ../pkgs/apple/swiftui-samples.nix {
    testSrc = ../../src/Tests/SwiftUI;
  };
  swiftSysroot = callPackage ../pkgs/apple/swift-sysroot.nix {
    supplementalSrc = ../../src/Libraries/SwiftSupplemental;
    python3 = pkgs.python3;
    overlaySrc = ../../src/Libraries/SwiftOverlays;
    objcApinotes = ../../src/Libraries/objc4/runtime/Module/ObjectiveC.apinotes;
    dispatchModulemap = ../../src/Libraries/libSystem/libdispatch/dispatch/darwin/module.modulemap;
    cfModulemap = ../../src/Frameworks/CoreFoundation/Base.subproj/module.modulemap;
    appleSdk = pkgs.appleSdk;
  };
  # the tz database CoreFoundation reads time zones from
  tzdata = pkgs.runCommand "puredarwin-tzdata" { meta.license = pkgs.tzdata.meta.license; } ''
    # CoreFoundation looks in /var/db/timezone, /usr/share/zoneinfo is the old name
    mkdir -p $out/var/db/timezone $out/usr/share $out/etc
    cp -r ${pkgs.tzdata}/share/zoneinfo $out/var/db/timezone/zoneinfo
    ln -s ../../var/db/timezone/zoneinfo $out/usr/share/zoneinfo
    ln -s /var/db/timezone/zoneinfo/UTC $out/etc/localtime
  '';
  swiftFrameworks = callPackage ../pkgs/apple/swift-frameworks.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    overlaySrc = ../../src/Libraries/SwiftOverlays;
    supplementalSrc = ../../src/Libraries/SwiftSupplemental;
    frameworksSrc = ../../src/Libraries/SwiftFrameworks;
    python3 = pkgs.python3;
    mesa = self.mesaNox;
  };
  swiftFoundationOverlay = callPackage ../pkgs/apple/swift-foundation-overlay.nix {
    overlaySrc = ../../src/Libraries/SwiftOverlays;
    foundationSrc = ../../src/Libraries/SwiftFoundation;
    patch = pkgs.gnupatch;
  };
  swiftSystem = callPackage ../pkgs/apple/swift-system.nix { };
  swiftAppObjects = callPackage ../pkgs/apple/swift-app-objects.nix {
    srcs = {
      Network = ../../src/Frameworks/Network;
      StoreKit = ../../src/Frameworks/StoreKit;
      WidgetKit = ../../src/Frameworks/WidgetKit;
    };
  };
  cryptokit = callPackage ../pkgs/apple/cryptokit.nix {
    src = ../../src/Frameworks/CryptoKit;
  };
  appintents = callPackage ../pkgs/apple/appintents.nix {
    src = ../../src/Frameworks/AppIntents;
  };
  swiftui = callPackage ../pkgs/apple/swiftui.nix {
    src = ../../src/Frameworks/SwiftUI;
    mesa = self.mesaNox;
  };
  # Charts.framework, Swift Charts drawn with SwiftUI
  charts = callPackage ../pkgs/apple/charts.nix {
    src = ../../src/Frameworks/Charts;
    mesa = self.mesaNox;
  };
  swiftSupplemental = callPackage ../pkgs/apple/swift-supplemental.nix {
    overlaySrc = ../../src/Libraries/SwiftOverlays;
    supplementalSrc = ../../src/Libraries/SwiftSupplemental;
    python3 = pkgs.python3;
  };
  system-information = callPackage ../pkgs/apps/system-information.nix {
    src = ../../src/Userspace/Argon/SystemInformation;
    appleSdk = pkgs.appleSdk;
  };
  systemFonts = callPackage ../pkgs/base/system-fonts.nix { };
  systemStarter = callPackage ../pkgs/apple/systemstarter.nix {
    src = self.libSystemSource;
    appleSdk = pkgs.appleSdk;
  };
  terminal = callPackage ../pkgs/apps/terminal.nix {
    src = ../../src/Userspace/Argon/Terminal;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
  };
  tllist = callPackage ../pkgs/wayland/tllist.nix { };
  toybox = callPackage ../pkgs/base/toybox.nix {
    toybox = pkgs.toybox;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  uigallery = callPackage ../pkgs/apps/uigallery.nix {
    src = ../../src/Tools/uigallery;
    appleSdk = pkgs.appleSdk;
  };
  unzip = callPackage ../pkgs/base/unzip.nix {
    unzip = pkgs.unzip;
    appleSdk = pkgs.appleSdk;
  };
  wayland = callPackage ../pkgs/wayland/wayland.nix {
    src = ../../src/ThirdParty/wayland;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  waylandProtocols = callPackage ../pkgs/wayland/wayland-protocols.nix {
    src = ../../src/ThirdParty/wayland-protocols;
  };
  windowserver = callPackage ../pkgs/apple/windowserver.nix {
    waylandScanner = pkgs.wayland-scanner;
    src = ../../src/Frameworks/WindowServer;
    appleSdk = pkgs.appleSdk;
  };
  winetricks = callPackage ../pkgs/apps/winetricks.nix {
    winetricks = pkgs.winetricks;
  };
  wirelessDiagnostics = callPackage ../pkgs/apple/wirelessdiagnostics.nix {
    src = "${self.wirelessDiagnosticsSource}/src/Libraries/WirelessDiagnostics";
  };
  wlroots = callPackage ../pkgs/wayland/wlroots.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    pdgopSource = ../../src/Libraries/PDGOP;
    xcb = self.libxcb;
    src = ../../src/ThirdParty/wlroots;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xcb-util-xrm = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xcb-util-xrm";
    version = pkgs.xcbutilxrm.version;
    src = pkgs.xcbutilxrm.src;
    deps = [ pkgs.xorgproto self.libX11 self.libxcb self.libxcb-util ];
    nativeDeps = [ pkgs.m4 pkgs.util-macros ];
    configureFlags = [
                    "--disable-devel-docs"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xcbWm = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-wm";
    version = pkgs.libxcb-wm.version;
    src = pkgs.libxcb-wm.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util ];
    nativeDeps = [ pkgs.m4 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xinit = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    guestPrefix = true;
    pname = "puredarwin-xinit";
    version = "1.4.4";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/xinit-1.4.4.tar.xz";
                    sha256 = "sha256-QKR8ehZMf5gc43h7Szf35BH7QyMdzeVD1wCUB12s/vk=";
                  };
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    preConfigureExtra = ''
                    export LIBS="-lX11 -lxcb -lXau -lXdmcp $LIBS"
                  '';
    configureFlags = [
                    "--with-xserver=/usr/bin/Xorg"
                    # launchd support here is the macOS org.x.startx plist machinery,
                    # which is unrelated to how PureDarwin starts X.
                    "--without-launchd"
                  ];
    postInstallExtra = ''
                    rm -f "$out/bin/startx"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xkbcommon = callPackage ../pkgs/x11/xkbcommon.nix {
    xkeyboard-config = self.xkeyboardConfig;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xrandr = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xrandr";
    version = "1.5.4";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/xrandr-1.5.4.tar.xz";
                    hash = "sha256-LK/MsqrySRpAaGdhF6DU+QqzB3JLlv/8VM0dqVN3lAA=";
                  };
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXrandr
                    self.libXrender
                    self.libXext
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    preConfigureExtra = ''
                    export LIBS="-lXrandr -lXrender -lXext -lX11 -lxcb -lXau -lXdmcp $LIBS"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xvfbFonts = callPackage ../pkgs/x11/xvfb-fonts.nix { };
  xvfbLibXinerama = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXinerama";
    version = pkgs.libXinerama.version;
    src = pkgs.libXinerama.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xvfbLibXpresent = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXpresent";
    version = pkgs.libXpresent.version;
    src = pkgs.libXpresent.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXfixes
                    self.libXrandr
                    self.libXrender
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xvfbLibXxf86vm = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXxf86vm";
    version = pkgs.libXxf86vm.version;
    src = pkgs.libXxf86vm.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xwayland = callPackage ../pkgs/x11/xwayland.nix {
    xwayland = pkgs.xwayland;
    xorgproto = pkgs.xorgproto;
    xtrans = pkgs.xtrans;
    xlib = self.libX11;
    xcb = self.libxcb;
    xvfbZlib = self.zlib;
    mesaGlHeaders = pkgs.mesa-gl-headers;
    mesa = self.mesaBuild;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xz = callPackage ../pkgs/base/xz.nix {
    xz = pkgs.xz;
    appleSdk = pkgs.appleSdk;
  };
  atspi2Core = callPackage ../pkgs/gtk/at-spi2-core.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) at-spi2-core meson ninja python3;
    appleSdk = pkgs.appleSdk;
  };
  automake = callPackage ../pkgs/base/automake.nix {
    automake = pkgs.automake;
    autoconf = pkgs.autoconf;
    perl = pkgs.perl;
  };
  cairo = callPackage ../pkgs/gtk/cairo.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) cairo xorgproto;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  cmake = callPackage ../pkgs/base/cmake.nix {
    libcurlDylib = self.libcurl;
    inherit (pkgs) cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  cursorTheme = callPackage ../pkgs/x11/cursor-theme.nix {
    inherit (pkgs) vanilla-dmz;
  };
  dbus = callPackage ../pkgs/gtk/dbus.nix {
    inherit (pkgs) dbus meson ninja python3 xorgproto;
    appleSdk = pkgs.appleSdk;
  };
  dillo = callPackage ../pkgs/apps/dillo.nix {
    inherit (pkgs) dillo util-macros;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gettext = pkgs.gettext;
    gnumake = pkgs.gnumake;
  };
  dmenu = callPackage ../pkgs/x11/dmenu.nix {
    inherit (pkgs) dmenu;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  # the ThinkPad X13s's device tree, which xnu-loader reads as EFI/BOOT/board.dtb, so the X13s image boots as is
  # the X13s tree xnu-loader reads from EFI/BOOT/board.dtb, with the fixups its dtb-sc8280xp-x13s makes:
  # 0x7ff00002 is the loader's /arm-io/gic (one interrupt cell, the GIC INTID), so the devices PD drives
  # take their interrupts from it
  dtbSc8280xpX13s = let
    tlmm = "/soc@0/pinctrl@f100000";
    i2c21 = "/soc@0/geniqup@8c0000/i2c@894000";
    i2c4 = "/soc@0/geniqup@9c0000/i2c@990000";        # touchscreen
    i2c11 = "/soc@0/geniqup@ac0000/i2c@a8c000";       # pm8008
    usb2 = "/soc@0/usb@a4f8800/usb@a400000";          # the multiport controller's core
    usb0 = "/soc@0/usb@a6f8800/usb@a600000";
    usb1 = "/soc@0/usb@a8f8800/usb@a800000";
    gpu = "/soc@0/gpu@3d00000";
    gmu = "/soc@0/gmu@3d6a000";
    gpusmmu = "/soc@0/iommu@3da0000";
    pcie4 = "/soc@0/pcie@1c00000";                    # the WCN6855 wifi
    venus = "/soc@0/video-codec@aa00000";             # the video decoder
    gic = { type = "x"; value = "0x7ff00002"; };
    irq = node: value: [ (gic // { inherit node; prop = "interrupt-parent"; }) { inherit node value; prop = "interrupts"; type = "u"; } ];
  in callPackage ../pkgs/boot/linux-dtb.nix {
    # 7.3, not 6.14: its tree has PDQcomIris's video-codec@aa00000, clock-controller@abf0000 and pil_video_mem
    linuxSrc = self.linux73Src;
    dts = "qcom/sc8280xp-lenovo-thinkpad-x13s.dts";
    xz = pkgs.xz;
    fixups = [
      # PDQcomTLMM counts pins from ngpios, the tree says it with gpio-ranges
      { node = tlmm; prop = "ngpios"; type = "u"; value = "230"; }
    ]
    ++ irq tlmm "240"                 # SPI 208
    ++ irq i2c21 "619"                # SPI 587
    ++ irq i2c4 "637"                 # SPI 605
    ++ irq i2c11 "388"                # SPI 356
    ++ irq usb2 "165"                 # SPI 133
    ++ irq usb0 "835"                 # SPI 803
    ++ irq usb1 "842"                 # SPI 810
    # PDDRMmsm's a690 (src/Kernel/Extensions/Graphics/PDDRMmsm/spec/a690-sc8280xp-bringup.md section 2)
    ++ irq gpu "332"                  # SPI 300
    ++ irq gmu [ "336" "337" ]        # SPI 304 hfi, 305 gmu
    # 2 global SPIs 672-673, then the 12 context SPIs 678-689
    ++ irq gpusmmu ([ "704" "705" ] ++ map toString (pkgs.lib.range 710 721))
    # PDQcomIris (src/Kernel/Extensions/Media/PDQcomIris/spec/iris-sc8280xp-decode.md section 1)
    ++ irq venus "206"                # SPI 174
    ++ [
      # probing pcie3a (the wwan slot) reset the machine right after its root port was read
      { node = "/soc@0/pcie@1c10000"; prop = "status"; value = "disabled"; }
    ]
    # PDDesignWarePCI's iMSI for the WCN6855: msi0-3 (SPI 141-144) as GIC INTIDs, and 64MiB below 4GiB for
    # its 32-bit dma, which the loader allocates at boot (puredarwin,dma32)
    ++ irq pcie4 [ "173" "174" "175" "176" ]
    ++ [ { node = pcie4; prop = "puredarwin,dma32-size"; type = "x"; value = "0x4000000"; } ];
  };
  dtbTegra210P2371_2180 = callPackage ../pkgs/boot/linux-dtb.nix {
    linuxSrc = self.linux614Src;
    dts = "nvidia/tegra210-p2371-2180.dts";
    fixups = [ { node = "/gpu@57000000"; prop = "status"; value = "okay"; } ];
    xz = pkgs.xz;
  };
  fltk = callPackage ../pkgs/apps/fltk.nix {
    inherit (pkgs) fltk_1_3 util-macros;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gettext = pkgs.gettext;
    gnumake = pkgs.gnumake;
  };
  fontconfig = callPackage ../pkgs/x11/fontconfig.nix {
    inherit (pkgs) fontconfig;
    nativeMesonTools = self.nativeMesonToolsDir;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  foundation = callPackage ../pkgs/apple/foundation.nix {
    dnssdInclude = ../../src/Libraries/mDNSResponder/mDNSShared;
    notifyInclude = ../../src/Libraries/XPC/notify;
    src = "${self.foundationSource}/src/Frameworks/Foundation";
    appleSdk = pkgs.appleSdk;
  };
  freetype2 = callPackage ../pkgs/x11/xvfb-freetype.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) zlib freetype;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  fribidi = callPackage ../pkgs/gtk/fribidi.nix {
    inherit (pkgs) fribidi;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  gdkPixbuf = callPackage ../pkgs/gtk/gdk-pixbuf.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) gdk-pixbuf meson ninja python3;
    appleSdk = pkgs.appleSdk;
  };
  glfw = callPackage ../pkgs/gpu/glfw-pd.nix {
    inherit (pkgs.glfw) src version;
    xHeaders = [ self.libX11SharedBuild self.libXextSharedBuild self.libXrenderSharedBuild self.libXrandrSharedBuild
                    self.libXfixesSharedBuild self.libXiSharedBuild self.libXcursorSharedBuild pkgs.libXinerama ];
    compatInclude = ../../nix/pkgs/wayland/pd-compat-include;
    inherit (pkgs) xorgproto;
  };
  glib = callPackage ../pkgs/gtk/glib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) glib;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  gluBuild = callPackage ../pkgs/mesa/glu.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    mesa = self.mesaBuild;
    inherit (pkgs) meson ninja pkg-config;
    appleSdk = pkgs.appleSdk;
  };
  gtk3 = callPackage ../pkgs/gtk/gtk3.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    mesa = self.mesaBuild;
    inherit (pkgs) gtk3 xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  gtkLayerShell = callPackage ../pkgs/wayland/gtk-layer-shell.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    mesa = self.mesaBuild;
    inherit (pkgs) gtk-layer-shell xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  harfbuzz = callPackage ../pkgs/gtk/harfbuzz.nix {
    inherit (pkgs) harfbuzz;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  i3 = callPackage ../pkgs/x11/i3.nix {
    inherit (pkgs) i3;
    inherit (pkgs) xorgproto;
    libxcb-wm = self.xcbWm;
    libxcb-cursor = self.libxcbcursor;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    bash = pkgs.bash;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  jsonc = callPackage ../pkgs/apps/json-c.nix {
    src = pkgs.json_c.src;
    inherit (pkgs) cmake ninja pkg-config;
    appleSdk = pkgs.appleSdk;
  };
  libcurl = callPackage ../pkgs/base/libcurl-dylib.nix {
    inherit (pkgs) curl;
    openssl = self.opensslThreads;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gnum4 = pkgs.gnum4;
    gnumake = pkgs.gnumake;
  };
  libdisplayInfo = callPackage ../pkgs/mesa/libdisplay-info.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) libdisplay-info hwdata;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  libdrm = callPackage ../pkgs/x11/libdrm.nix {
    puredarwinSource = ../../src/Libraries/libdrm;
    src = pkgs.libdrm.src;
    inherit (pkgs) meson ninja pkg-config python3;
    appleSdk = pkgs.appleSdk;
  };
  libepoxy = callPackage ../pkgs/gtk/libepoxy.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    mesa = self.mesaBuild;
    inherit (pkgs) libepoxy xorgproto meson ninja python3;
    appleSdk = pkgs.appleSdk;
  };
  libgcrypt = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libgcrypt";
    inherit (pkgs.libgcrypt) version src;
    deps = [ self.libgpg-error ];
    configureFlags = [
                    "--disable-doc"
                    "--disable-tests"
                    "--disable-asm"
                    "--with-libgpg-error-prefix=${self.libgpg-error}"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libgpg-error = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libgpg-error";
    inherit (pkgs.libgpg-error) version src;
    postPatchExtra = ''
                    cp src/syscfg/lock-obj-pub.x86_64-apple-darwin.h \
                       src/syscfg/lock-obj-pub.darwin20.4.h
                  '';
    preConfigureExtra = ''
                    export CFLAGS="$CFLAGS -include sys/stat.h"
                  '';
    configureFlags = [
                    "--disable-nls"
                    "--disable-doc"
                    "--disable-tests"
                    "--disable-languages"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  ladybird-simdjson = ladybirdDeps.simdjson;
  ladybird-simdutf = ladybirdDeps.simdutf;
  ladybird-fast-float = ladybirdDeps."fast-float";
  ladybird-zmij = ladybirdDeps.zmij;
  ladybird-wuffs = ladybirdDeps.wuffs;
  ladybird-llvm-libc = ladybirdDeps."llvm-libc";
  ladybird-pdfjs = ladybirdDeps.pdfjs;
  ladybird-mimalloc = ladybirdDeps.mimalloc;
  ladybird-brotli = ladybirdDeps.brotli;
  ladybird-zstd = ladybirdDeps.zstd;
  ladybird-tiff = ladybirdDeps.tiff;
  ladybird-libyuv = ladybirdDeps.libyuv;
  ladybird-opus = ladybirdDeps.opus;
  ladybird-dav1d = ladybirdDeps.dav1d;
  ladybird-libavif = ladybirdDeps.libavif;
  ladybird-icu78 = ladybirdDeps.icu78;
  ladybird-libwebp = ladybirdDeps.libwebp;
  ladybird-harfbuzz = ladybirdDeps.harfbuzz;
  ladybird-rust = callPackage ../pkgs/ladybird/rust-darwin.nix { inherit pkgs; };
  ladybird-sdl3 = ladybirdExtraDeps.sdl3;
  ladybird-curl = ladybirdExtraDeps.curl;
  ladybird-ffmpeg = ladybirdExtraDeps.ffmpeg-ladybird;
  ladybird-angle = callPackage ../pkgs/ladybird/angle.nix { inherit pkgs; appkit = self.appkit-sdk; };
  ladybird-skia = callPackage ../pkgs/ladybird/skia.nix { inherit pkgs ladybirdDeps; appkit = self.appkit-sdk; };
  ladybird-qtbase = callPackage ../pkgs/ladybird/qt6.nix { inherit pkgs ladybirdDeps; appkit = self.appkit-sdk; };
  ladybird = callPackage ../pkgs/ladybird/default.nix { inherit pkgs ladybirdDeps ladybirdExtraDeps; openssl = self.opensslThreads; appkit = self.appkit-sdk; };
  # Ladybird.app in /Applications, the default browser of the desktop images
  ladybird-app = pkgs.runCommand "puredarwin-ladybird-app" {
    meta.license = lib.licenses.bsd2;
    # Ladybird and the Qt, ANGLE and Skia it carries, for the image's licences and sources
    passthru.licenceComponents = [ self.ladybird self.ladybird-qtbase ];
  } ''
    mkdir -p $out/Applications
    cp -a ${self.ladybird}/bundle/Ladybird.app $out/Applications/
    chmod -R u+w $out/Applications/Ladybird.app
    # the cross build makes an empty app_icon.icns without iconutil, the Dock and Finder take AppIcon.png first
    cp ${self.ladybird.src}/UI/Icons/macos/app_icon.iconset/icon_512x512.png $out/Applications/Ladybird.app/Contents/Resources/AppIcon.png
  '';
  libjpeg = callPackage ../pkgs/base/libjpeg-turbo.nix {
    inherit (pkgs) libjpeg_turbo cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  libpng = callPackage ../pkgs/gtk/libpng.nix {
    inherit (pkgs) libpng;
    appleSdk = pkgs.appleSdk;
  };
  libpsl = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libpsl";
    inherit (pkgs.libpsl) version;
    src = pkgs.runCommand "libpsl-src-${pkgs.libpsl.version}" { nativeBuildInputs = [ pkgs.lzip ]; } ''
                    lzip -dc ${pkgs.libpsl.src} | tar -x
                    mkdir -p $out
                    cp -R libpsl-*/. $out/
                    chmod -R u+w $out
                  '';
    nativeDeps = [ pkgs.python3 ];
    configureFlags = [ "--disable-runtime" "--enable-builtin" "--with-psl-file=${pkgs.publicsuffix-list}/share/publicsuffix/public_suffix_list.dat" "--disable-man" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libsoup = callPackage ../pkgs/base/libsoup.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    inherit (pkgs) meson ninja pkg-config python3;
    libsoup = pkgs.libsoup_3;
    appleSdk = pkgs.appleSdk;
  };
  libtasn1 = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libtasn1";
    inherit (pkgs.libtasn1) version src;
    configureFlags = [ "--disable-doc" "--disable-gtk-doc" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libutf8proc = callPackage ../pkgs/base/libutf8proc.nix {
    inherit (pkgs) libutf8proc;
    appleSdk = pkgs.appleSdk;
  };
  libwebp = callPackage ../pkgs/base/libwebp.nix {
    inherit (pkgs) libwebp cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  libwnck = callPackage ../pkgs/xfce/libwnck.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    startupNotification = self.startup-notification;
    inherit (pkgs) libwnck xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  libxcvt = callPackage ../pkgs/x11/xvfb-libxcvt.nix {
    inherit (pkgs) libxcvt;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  libxml2 = callPackage ../pkgs/base/libxml2.nix {
    inherit (pkgs) libxml2 meson ninja python3 git;
    appleSdk = pkgs.appleSdk;
  };
  libzDylib = callPackage ../pkgs/base/libz-dylib.nix {
    inherit (pkgs) zlib;
    appleSdk = pkgs.appleSdk;
  };
  mesaBuild = callPackage ../pkgs/mesa/mesa.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    libX11 = self.libX11SharedBuild;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    virglWinsysSrc = ../../nix/pkgs/mesa/virgl-puredarwin;
    virglAbiHeader = ../../src/Kernel/Extensions/VirtIO/IOVirtIOGPU/IOVirtIOGPU3DShared.h;
    inherit (pkgs) meson ninja pkg-config python3 bison flex xorgproto xtrans;
    appleSdk = pkgs.appleSdk;
    libelf = pkgs.libelf;
      libdrmAmdgpu = null;
  };
  mesaDemos = callPackage ../pkgs/mesa/mesa-demos.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    mesa = self.mesaBuild;
    openglFramework = self.openglFrameworkBuild;
    inherit (pkgs) meson ninja pkg-config xorgproto xtrans;
    appleSdk = pkgs.appleSdk;
    wayland = pkgs.wayland;
    waylandProtocols = null;
    waylandScanner = null;
    xkbcommon = null;
  };
  meson = callPackage ../pkgs/base/meson.nix {
    inherit (pkgs) meson;
  };
  metal-pd = callPackage ../pkgs/gpu/metal-pd.nix {
    vulkanHeaders = pkgs.vulkan-headers;
    inherit (pkgs) spirv-headers glm stb xxd;
  };
  neuswc = callPackage ../pkgs/wayland/neuswc.nix {
    libdrm = null;
    pdwmSource = ../../src/Userspace/Argon/pdwm/pdwm.c;
    freetype = self.freetype2;
    mesaNox = self.mesa;
    xkbcommon = self.xkbcommonNoxBuild;
    src = ../../src/ThirdParty/neuswc;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  nghttp2 = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-nghttp2";
    inherit (pkgs.nghttp2) version src;
    configureFlags = [ "--enable-lib-only" "--disable-python-bindings" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  ninja = callPackage ../pkgs/base/ninja.nix {
    inherit (pkgs) ninja;
    appleSdk = pkgs.appleSdk;
  };
  openglFrameworkBuild = callPackage ../pkgs/apple/opengl-framework.nix {
    mesa = self.mesaBuild;
    glu = self.gluBuild;
    libX11 = self.libX11SharedBuild;
    inherit (pkgs) xorgproto;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    src = ../../src/Frameworks/OpenGL;
    appleSdk = pkgs.appleSdk;
  };
  pango = callPackage ../pkgs/gtk/pango.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) pango;
    freetype = self.freetype2;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  pixman = callPackage ../pkgs/x11/xvfb-pixman.nix {
    inherit (pkgs) pixman;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  sqlite = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-sqlite";
    inherit (pkgs.sqlite) version;
    src = pkgs.runCommand "sqlite-src-${pkgs.sqlite.version}" { nativeBuildInputs = [ pkgs.unzip ]; } ''
                    unzip -q ${pkgs.sqlite.src}
                    mkdir -p $out
                    cp -R sqlite-src-*/. $out/
                    chmod -R u+w $out
                  '';
    configureFlags = [ "--disable-readline" "--disable-editline" ];
    deps = [ self.zlib ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  venus-tests = callPackage ../pkgs/gpu/venus-tests.nix {
    vulkanHeaders = pkgs.vulkan-headers;
    inherit (pkgs) glslang;
  };
  vte = callPackage ../pkgs/gtk/vte.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    version = "0.70.6";
    src = self.vteSrc;
    glibNative = pkgs.glib.dev;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  vulkan-tools = callPackage ../pkgs/mesa/vulkan-tools.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    vulkanTools = pkgs.vulkan-tools;
    vulkanHeaders = pkgs.vulkan-headers;
    libX11 = self.libX11SharedBuild;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    libXrandr = self.libXrandrSharedBuild;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  vulkanLoader = callPackage ../pkgs/mesa/vulkan-loader.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    vulkanLoader = pkgs.vulkan-loader;
    vulkanHeaders = pkgs.vulkan-headers;
    libX11 = self.libX11SharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    libXrandr = self.libXrandrSharedBuild;
    libXrender = self.libXrenderSharedBuild;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  waylandScanner = callPackage ../pkgs/wayland/wayland-scanner.nix {
    src = ../../src/ThirdParty/wayland;
    inherit (pkgs) expat libxml2;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  # the minimal built-in browser, compiled against the same libraries webkitgtk was
  web = callPackage ../pkgs/apps/web.nix {
    src = ../../src/Userspace/Argon/Web;
    icon = ../../src/Userspace/Argon/Dock/Resources/web.svg;
    webkitgtk = self.webkitgtk;
    deps = self.webkitgtk.buildInputs;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
    inherit (pkgs) pkg-config;
  };
  webkitgtk = callPackage ../pkgs/apps/webkitgtk.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    libxml2Native = pkgs.libxml2;
    inherit (pkgs) cmake ninja pkg-config python3 perl ruby gperf unifdef;
    webkitgtk = pkgs.webkitgtk_6_0;
    mesa = self.mesaBuild;
    deps = [
                    self.glib self.pcre2 self.libffi self.zlib self.libiconv
                    self.cairo self.cairoGobject self.pixman
                    self.pango self.fribidi self.harfbuzz self.freetype2
                    self.fontconfig self.expat
                    self.gdkPixbuf self.libepoxy self.atspi2Core self.dbus self.libpng
                    self.gtk3 self.icu self.libxml2
                    self.libsoup self.sqlite self.libpsl self.nghttp2
                    self.libgcrypt self.libgpg-error self.libtasn1 self.libjpeg self.libwebp
                    self.wayland self.waylandProtocols self.xkbcommon self.mesaBuild
                    self.libX11 self.libxcb self.libXau self.libXdmcp
                    self.libXext self.libXrender self.libXfixes
                    self.libXcomposite self.libXdamage
                    pkgs.xorgproto
                  ];
    appleSdk = pkgs.appleSdk;
  };
  wine = callPackage ../pkgs/apps/wine.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    linkStubs = self.frameworkLinkStubs;
    metalObjc = self.metalObjcPdNoxBuild;
    inherit (pkgs) perl;
    mingwGcc = pkgs.pkgsCross.mingwW64.buildPackages.gcc;
    mingwBintools = pkgs.pkgsCross.mingwW64.buildPackages.bintools;
    mingwGcc32 = pkgs.pkgsCross.mingw32.buildPackages.gcc;
    mingwBintools32 = pkgs.pkgsCross.mingw32.buildPackages.bintools;
    inherit (pkgs) python3;
    wine = pkgs.wine64;
    inherit (pkgs) xorgproto flex bison;
    libX11 = self.libX11SharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    libXext = self.libXextSharedBuild;
    libXrender = self.libXrenderSharedBuild;
    libXfixes = self.libXfixesSharedBuild;
    libXi = self.libXiSharedBuild;
    libXcursor = self.libXcursorSharedBuild;
    libXrandr = self.libXrandrSharedBuild;
    freetype = self.freetype2;
    mesa = self.mesaBuild;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  wineTools = callPackage ../pkgs/apps/wine-tools.nix {
    wine = pkgs.wine64;
    inherit (pkgs) flex bison freetype;
    peCc = if pkgs.stdenv.buildPlatform.isAarch then self.mingwAarch64.cc else null;
    gnumake = pkgs.gnumake;
  };
  xcalc = callPackage ../pkgs/x11/xcalc.nix {
    xcalc = pkgs.xcalc;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xclock = callPackage ../pkgs/x11/xclock.nix {
    xclock = pkgs.xclock;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gettext = pkgs.gettext;
    gnumake = pkgs.gnumake;
  };
  xeyes = callPackage ../pkgs/x11/xeyes.nix {
    xeyes = pkgs.xeyes;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xkbcomp = callPackage ../pkgs/x11/xvfb-xkbcomp.nix {
    inherit (pkgs) xkbcomp xorgproto;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xmessage = callPackage ../pkgs/x11/xmessage.nix {
    xmessage = pkgs.xmessage;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xorg = callPackage ../pkgs/x11/xorg.nix {
    xorg-server = pkgs.xorg-server;
    xvfbZlib = self.zlib;
    inherit (pkgs) xorgproto xtrans;
    libXdmcp = pkgs.libxdmcp;
    mesa = self.mesaBuild;
    mesaGlHeaders = pkgs.mesa-gl-headers;
    glHeaders = pkgs.libglvnd.dev;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xrdb = callPackage ../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xrdb";
    version = "1.2.3";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/xrdb-1.2.3.tar.xz";
                    sha256 = "sha256-yI9WAkMnjIls5PySrlpForUFoxb/pCf+VbAuXVkUxOQ=";
                  };
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXmu
                    self.libXt
                    self.libXext
                    self.libSM
                    self.libICE
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    preConfigureExtra = ''
                    export LIBS="-lXmu -lXt -lXext -lX11 -lxcb -lXau -lXdmcp -lSM -lICE $LIBS"
                  '';
    configureFlags = [
                    "--with-cpp=/usr/bin/cpp,/bin/cpp"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xterm = callPackage ../pkgs/x11/xterm.nix {
    xterm = pkgs.xterm;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xvfb = callPackage ../pkgs/x11/xvfb.nix {
    xorg-server = pkgs.xorg-server;
    xvfbZlib = self.zlib;
    inherit (pkgs) xorgproto xtrans;
    libXdmcp = pkgs.libxdmcp;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  yajl = callPackage ../pkgs/base/yajl.nix {
    inherit (pkgs) yajl;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
  };
  zlib = callPackage ../pkgs/x11/xvfb-zlib.nix {
    inherit (pkgs) zlib;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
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
  fastfetchNox = self.fastfetch.override {
                withX11 = false;
                mesa = self.mesaNox;
                glu = self.gluNox;
                openglFramework = self.openglFrameworkNox;
                libX11 = null; libXext = null; libxcb = null;
                libXau = null; libXdmcp = null;
              };
  gluNox = self.gluBuild.override { mesa = self.mesa; };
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
  libdrmAmdgpu = self.libdrm.override { amdgpu = true; nouveau = true; radeon = true; };
  sdl2 = callPackage ../pkgs/apps/sdl2.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    appleSdk = pkgs.appleSdk;
    xkbcommon = self.xkbcommonNox;
    mesa = self.mesaNox;
    inherit (pkgs) fetchFromGitHub cmake ninja pkg-config;
  };
  ffmpeg = callPackage ../pkgs/apps/ffmpeg.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    appleSdk = pkgs.appleSdk;
    libdrm = self.libdrmAmdgpu;
    vulkanHeaders = pkgs.vulkan-headers;
    src = pkgs.ffmpeg.src;
    version = pkgs.ffmpeg.version;
    inherit (pkgs) pkg-config nasm gnumake perl;
  };
  libva = callPackage ../pkgs/gpu/libva.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    appleSdk = pkgs.appleSdk;
    libdrm = self.libdrmAmdgpu;
    src = pkgs.libva-minimal.src;
    version = pkgs.libva-minimal.version;
    inherit (pkgs) meson ninja pkg-config;
  };
  libepoxyNox = self.libepoxy.override {
                withX11 = false;
                mesa = self.mesaNox;
                libX11 = null; xorgproto = null;
              };
  librsvgNox = self.librsvg.override {
                deps = [
                  self.glib self.gdkPixbuf self.cairoNox self.cairoGobjectNoxBuild self.pangoNoxBuild
                  self.libxml2 self.libcroco self.libpng self.freetype2 self.fontconfig
                  self.fribidi self.harfbuzzNoxBuild self.expat self.pcre2 self.libffi
                  self.libiconv self.zlib self.pixman
                ];
              };
  mesaAmdgpu = self.mesaNox.override {
                withAmdgpuDrm = true;
                libdrmAmdgpu = self.libdrmAmdgpu;
                libelf = self.libelf;
                libva = self.libva;
              };
  mesaDemosNox = self.mesaDemos.override {
                withX11 = false;
                mesa = self.mesaNox;
                wayland = self.wayland;
                xkbcommon = self.xkbcommonNoxBuild;
                waylandScanner = self.waylandScanner;
                waylandProtocols = self.waylandProtocols;
                libX11 = null; libXext = null; libxcb = null; libXau = null;
                libXdmcp = null; xorgproto = null; xtrans = null;
              };
  mesaGpu = self.mesaAmdgpu.override {
              withIntelDrm = true;
              withNouveauDrm = true;
              withVirgl = true;
              virglDrm = true;
              mesaClcTools = pkgs.mesa.cross_tools;
            };
  mesaNox = self.mesaBuild.override {
                withX11 = false;
                libX11 = null; libXext = null; libxcb = null; libXau = null;
                libXdmcp = null; libXxf86vm = null; xorgproto = null; xtrans = null;
              };
  metalAppleSamplesNox = self.metal-apple-samples.override { metalObjc = self.metalObjcPdNox; };
  metalObjcPdNox = self.metalObjc.override {
                vulkanLoader = self.vulkanLoaderNox;
                metalPd = self.metalPdNox;
              };
  metalPdNox = self.metal-pd.override { vulkanLoader = self.vulkanLoaderNox; };
  mpsNox = self.mps.override { metalObjc = self.metalObjcPdNox; };
  openglFrameworkNox = self.openglFrameworkBuild.override {
                withX11 = false;
                mesa = self.mesaNox;
                glu = self.gluNox;
                libX11 = null; xorgproto = null; libXext = null;
                libxcb = null; libXau = null; libXdmcp = null;
              };
  opensslThreads = self.openssl.override { withThreads = true; };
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
  venusTestsNox = self.venus-tests.override { vulkanLoader = self.vulkanLoaderNox; };
  vulkanLoaderNox = self.vulkanLoader.override {
                withX11 = false;
                libX11 = null; libxcb = null; libXau = null; libXdmcp = null;
                libXrandr = null; libXrender = null; xorgproto = null;
              };
  vulkanToolsNox = self.vulkan-tools.override {
                withX11 = false;
                vulkanLoader = self.vulkanLoaderNox;
                libX11 = null; libXext = null; libxcb = null; libXau = null;
                libXdmcp = null; libXrandr = null; xorgproto = null;
              };
  wlrootsNox = self.wlroots.override {
                withXwayland = false;
                xcb = null;
                xcbWm = null;
                xwayland = null;
                xkbcommon = self.xkbcommonNox;
              };
  xkbcommonNox = self.xkbcommon.override {
                withX11 = false;
                libxcb = null; libXau = null; libXdmcp = null;
              };
  # pd-selftest: system checks and app launches on the machine itself, compat.py's app runs on its local backend.
  # Python only, the same files on every architecture
  pd-selftest = pkgs.runCommand "puredarwin-pd-selftest" { meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ]; } ''
                d=$out/usr/share/pd-selftest
                mkdir -p $d/compat $d/appsweep $d/selftest $out/usr/bin
                cp ${../../tools/compat/compat.py} $d/compat/compat.py
                cp ${../../tools/compat/compatdb.py} $d/compat/compatdb.py
                cp ${../../tools/compat/apps.json} $d/compat/apps.json
                cp ${../../tools/appsweep/appsweep.py} $d/appsweep/appsweep.py
                cp ${../../tools/selftest/pd-selftest.py} $d/selftest/pd-selftest.py
                printf '%s\n' '#!/bin/sh' 'exec /usr/bin/python3 /usr/share/pd-selftest/selftest/pd-selftest.py "$@"' > $out/usr/bin/pd-selftest
                chmod 755 $out/usr/bin/pd-selftest
              '';
  activity = self.utilityApp { appName = "Activity"; appDir = "Activity"; installDir = "Applications/Utilities"; iconSvg = "activity.svg"; description = "PureDarwin Activity: processes, cores and memory"; };
  argon-session = pkgs.runCommand "puredarwin-argon-session" { meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ]; } ''
                install -Dm755 ${../../src/Userspace/Argon/argon-session/argon-session} \
                  $out/usr/libexec/argon-session
                install -Dm644 ${../../src/Userspace/Argon/argon-session/org.puredarwin.argon.plist} \
                  $out/System/Library/LaunchDaemons/org.puredarwin.argon.plist
                install -Dm755 ${../../src/Userspace/Argon/argon-session/pd-user-session} \
                  $out/usr/libexec/pd-user-session
              '';
  cctools = self.mkPureDarwin {
              pname = "puredarwin-cctools";
              src = self.cctoolsSource;
              buildTargets = [
                "lipo_selfhost" "size_selfhost" "strings_selfhost" "checksyms_selfhost"
                "iig_selfhost" "ld64_selfhost"
                "ar_selfhost" "nm_selfhost" "libtool_selfhost" "ranlib_selfhost"
                "otool_selfhost"
                "redo_prebinding_selfhost"
                "seg_hack_selfhost" "install_name_tool_selfhost"
                "indr_selfhost" "strip_selfhost" "segedit_selfhost" "pagestuff_selfhost"
                "codesign_allocate_selfhost" "bitcode_strip_selfhost" "ctf_insert_selfhost"
                "check_dylib_selfhost" "cmpdylib_selfhost" "inout_selfhost"
                "nmedit_selfhost"
              ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableUserspace = false;
              enableTools = true;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
              extraCmakeFlags = [
                "-DPUREDARWIN_ENABLE_SELFHOST_CCTOOLS=ON"
                "-DPUREDARWIN_IIG_SOURCE=${self.iig-tools}"
                # libc++ 21 keeps basic_string, to_string and operator new in the dylib
                "-DPUREDARWIN_SELFHOST_LIBCXX_DIR=${self.libcxxDylib}/usr/lib"
                "-DPUREDARWIN_SELFHOST_LIBCXXABI_DIR=${self.libcxxabiDylib}/usr/lib"
              ];
            };
  diskArbitration = (self.mkPureDarwin {
                pname = "puredarwin-diskarbitration";
                # libSystem's headers and link stub only, an edit to its code leaves this alone
                prebuiltLibSystem = self.libSystemForLink;
                libSystemHeadersOnly = true;
                src = self.diskArbitrationSource;
                buildTargets = [ "DiskArbitration" "diskarbitrationd" ];
                enableProjects = false;
                enableKernel = false;
                enableUserspace = false;
                installUserland = false;
                installKernel = false;
                extraCmakeFlags = [
                  "-DPUREDARWIN_ENABLE_DISKARBITRATION=ON"
                  "-DPUREDARWIN_COREFOUNDATION_PREFIX=${self.corefoundation}"
                  "-DPUREDARWIN_IOKIT_PREFIX=${self.iokit}"
                  "-DPUREDARWIN_SECURITY_PREFIX=${self.security}"
                  "-DPUREDARWIN_SYSTEMCONFIGURATION_PREFIX=${self.systemConfiguration}"
                ];
              }).overrideAttrs (old: {
                installPhase = ''
                  runHook preInstall
                  fw="$out/System/Library/Frameworks/DiskArbitration.framework"
                  mkdir -p "$fw/Versions/A/Headers"
                  cp build-nix/src/Libraries/DiskArbitration/libDiskArbitration.dylib \
                    "$fw/Versions/A/DiskArbitration"
                  cp -a src/Libraries/DiskArbitration/include/DiskArbitration/. \
                    "$fw/Versions/A/Headers/"
                  ln -s A "$fw/Versions/Current"
                  ln -s Versions/Current/DiskArbitration "$fw/DiskArbitration"
                  ln -s Versions/Current/Headers "$fw/Headers"
                  mkdir -p "$out/usr/lib"
                  ln -s "../../System/Library/Frameworks/DiskArbitration.framework/Versions/A/DiskArbitration" \
                    "$out/usr/lib/libDiskArbitration.dylib"
                  mkdir -p "$out/include"
                  cp -a src/Libraries/DiskArbitration/include/DiskArbitration "$out/include/"
                  mkdir -p "$out/usr/libexec" "$out/System/Library/LaunchDaemons"
                  cp build-nix/src/Libraries/DiskArbitration/diskarbitrationd \
                    "$out/usr/libexec/diskarbitrationd"
                  cp src/Libraries/DiskArbitration/diskarbitrationd/com.apple.diskarbitrationd.plist \
                    "$out/System/Library/LaunchDaemons/"
                  runHook postInstall
                '';
              });
  disks = self.utilityApp { appName = "Disks"; appDir = "Disks"; installDir = "Applications/Utilities"; iconSvg = "disks.svg"; description = "PureDarwin Disks: drives, partitions and volumes"; };
  gnutls = self.mkSharedXorgLib {
              pname = "puredarwin-gnutls";
              inherit (pkgs.gnutls) version src;
              deps = [ self.nettle-shared ];
              postPatchExtra = ''
                substituteInPlace configure lib/Makefile.in \
                  --replace ' -framework Security -framework CoreFoundation' ""
                # The keychain trust store goes with those frameworks. The header
                # is included whether or not that code path is compiled, and here
                # it is not: DEFAULT_TRUST_STORE_FILE wins the #if chain.
                substituteInPlace lib/system/certs.c \
                  --replace-fail '#ifdef __APPLE__' '#if 0'
              '';
              configureFlags = [
                "--with-default-trust-store-file=/etc/ssl/cert.pem"
                "--with-nettle-mini"
                "--with-included-libtasn1"
                "--with-included-unistring"
                "--without-p11-kit"
                "--without-idn"
                "--without-tpm"
                "--without-tpm2"
                "--without-brotli"
                "--without-zstd"
                "--without-zlib"
                "--disable-doc"
                "--disable-tools"
                "--disable-tests"
                "--disable-cxx"
                "--disable-nls"
                "--disable-libdane"
                "--disable-guile"
                "--disable-hardware-acceleration"
              ];
            };
  iconThemes = pkgs.runCommand "puredarwin-icon-themes" { meta.license = lib.flatten [ pkgs.hicolor-icon-theme.meta.license pkgs.adwaita-icon-theme.meta.license ]; } ''
                mkdir -p "$out/share/icons"
                cp -a ${pkgs.hicolor-icon-theme}/share/icons/hicolor "$out/share/icons/"
                cp -a ${pkgs.adwaita-icon-theme}/share/icons/Adwaita "$out/share/icons/"
                chmod -R u+w "$out/share/icons"
              '';
  iokitCFStatic = (self.mkPureDarwin {
                pname = "puredarwin-iokitcf-static";
                # libSystem's headers only, an edit to its code leaves this alone. An archive links
                # nothing, so the other architectures' overrides can keep this root
                prebuiltLibSystem = self.libSystemForLink;
                libSystemHeadersOnly = true;
                src = self.iokitCFSource;
                buildTargets = [ "IOKitCF" ];
                enableProjects = false;
                enableKernel = false;
                enableUserspace = false;
                installUserland = false;
                installKernel = false;
                extraCmakeFlags = [
                  "-DPUREDARWIN_ENABLE_IOKITCF=ON"
                  "-DPUREDARWIN_COREFOUNDATION_PREFIX=${self.corefoundation}"
                  "-DPUREDARWIN_LIBOBJC_PREFIX=${self.libobjc}"
                  "-DPUREDARWIN_FOUNDATION_PREFIX=${self.foundation}"
                ];
              }).overrideAttrs (old: {
                installPhase = ''
                  runHook preInstall
                  mkdir -p "$out/usr/lib/system"
                  cp build-nix/src/Libraries/IOKit/libIOKitCF.a "$out/usr/lib/system/"
                  mkdir -p "$out/include"
                  cp -a src/Libraries/IOKit/iokituser/include/IOKit "$out/include/"
                  runHook postInstall
                '';
              });
  libSystemLink = callPackage ../pkgs/toolchain/libsystem-link.nix { };
  libpmenergy = callPackage ../pkgs/apple/libpmenergy.nix { };
  libsandbox = callPackage ../pkgs/apple/libsandbox.nix {
    src = ../../src/Libraries/libsandbox;
    appleSdk = pkgs.appleSdk;
  };
  kerberos = callPackage ../pkgs/apple/kerberos.nix {
    src = ../../src/Frameworks/Kerberos;
    appleSdk = pkgs.appleSdk;
  };
  frameworkLinkStubs = callPackage ../pkgs/toolchain/framework-link-stubs.nix {
    appleSdk = pkgs.appleSdk;
  };
  linkStubSmoke = callPackage ../pkgs/toolchain/link-stub-smoke.nix {
    appleSdk = pkgs.appleSdk;
  };
  linkStubCheck = callPackage ../pkgs/toolchain/link-stub-check.nix {
    appleSdk = pkgs.appleSdk;
  };
  libSystem = self.mkPureDarwin {
              pname = "puredarwin-libsystem";
              src = self.libSystemSource;
              buildTargets = [ "libSystem_B_stub" "libDER_static" "dyld" "libsystem_kernel_static" "libdispatch_static" "XPC_libnv_static" "XPC_libinfo_static" "XPC_libxpc_static" "XPC_libignition_static" "XPC_launchd_static" "XPC_launchd_mig_static" "XPC_notify_client_static" "notifyd" "logd" ];
              enableUserspace = false;
              enableKernel = false;
              installUserland = false;
              installKernel = false;
              installLibSystem = true;
            };
  libX11SharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libX11";
              inherit (pkgs.libX11) version src;
              deps = [ pkgs.xorgproto pkgs.xtrans self.libxcbSharedBuild self.libXauSharedBuild self.libXdmcpSharedBuild ];
              configureFlags = [ "--disable-specs" "--enable-xlocaledir" ];
            };
  libXauSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXau";
              inherit (pkgs.libXau) version src;
              deps = [ pkgs.xorgproto ];
            };
  libXcursorSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXcursor";
              inherit (pkgs.libXcursor) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXrenderSharedBuild self.libXfixesSharedBuild ];
            };
  libXdmcpSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXdmcp";
              inherit (pkgs.libXdmcp) version src;
              deps = [ pkgs.xorgproto ];
            };
  libXextSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXext";
              inherit (pkgs.libXext) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXauSharedBuild ];
            };
  libXfixesSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXfixes";
              inherit (pkgs.libXfixes) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild ];
            };
  libXiSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXi";
              inherit (pkgs.libXi) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild self.libXfixesSharedBuild ];
            };
  libXrandrSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXrandr";
              inherit (pkgs.libXrandr) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild self.libXrenderSharedBuild ];
            };
  libXrenderSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXrender";
              inherit (pkgs.libXrender) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild ];
            };
  libXxf86vm = self.mkSharedXorgLib {
              pname = "puredarwin-libXxf86vm";
              inherit (pkgs.libXxf86vm) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild ];
            };
  libxcbSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libxcb";
              inherit (pkgs.libxcb) version src;
              deps = [ pkgs.xorgproto self.libXauSharedBuild self.libXdmcpSharedBuild ];
              nativeDeps = [ pkgs.python3 pkgs.xcb-proto ];
              configureFlags = [ "--disable-devel-docs" ];
              preConfigureExtra = ''
                export PYTHONPATH="${pkgs.xcb-proto}/${pkgs.python3.sitePackages}:$PYTHONPATH"
              '';
            };
  libxshmfence = self.mkSharedXorgLib {
              pname = "puredarwin-libxshmfence";
              inherit (pkgs.libxshmfence) version src;
              deps = [ pkgs.xorgproto ];
              # the fence of Linux's layout on shared ulocks: a Linux X server triggers it with a futex
              postPatchExtra = ''
                cp ${../pkgs/x11/xshmfence_ulock.h} src/xshmfence_pthread.h
                cp src/xshmfence_futex.c src/xshmfence_pthread.c
              '';
              configureFlags = [ "--with-shared-memory-dir=/tmp" ];
            };
  logs = self.utilityApp { appName = "Logs"; appDir = "Logs"; installDir = "Applications/Utilities"; iconSvg = "logs.svg"; description = "PureDarwin Logs: the kernel buffer and /var/log, followed live"; };
  nettle-shared = self.mkSharedXorgLib {
              pname = "puredarwin-nettle";
              inherit (pkgs.nettle) version src;
              configureFlags = [
                # its makefiles include every .o.d while parallel compiles still write them, a clean nix build needs none
                "--disable-dependency-tracking"
                "--enable-mini-gmp"
                "--disable-documentation"
                "--disable-assembler"
                "--disable-openssl"
              ];
            };
  pdVirglShim = (self.mkPureDarwin {
                pname = "puredarwin-pd-virgl-shim";
                src = self.userlandSourceFor "puredarwin-pd-virgl-shim-source" [ "Graphics/pd-virgl-shim" ];
                buildTargets = [ "pd_virgl_shim" ];
                enableProjects = false;
                enableKernel = false;
                enableLibraries = false;
                installUserland = false;
                installKernel = false;
                # links only libSystem's exports, so the link stub, an edit to libSystem's code leaves Mesa alone
                prebuiltLibSystem = self.libSystemForLink;
              }).overrideAttrs (old: {
                installPhase = ''
                  runHook preInstall
                  mkdir -p $out/usr/lib $out/include
                  ar=${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-ar
                  mkdir -p repack && ( cd repack && \
                    "$ar" x ../build-nix/src/Userspace/Graphics/pd-virgl-shim/libpd_virgl_shim.a )
                  ${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-clang \
                    -dynamiclib -fuse-ld=${self.nativeLd}/bin/ld -nostdlib \
                    -L${self.libSystemForLink}/usr/lib \
                    -Wl,-install_name,/usr/lib/libpd_virgl_shim.dylib \
                    -Wl,-platform_version,macos,26.5,26.5 -Wl,-fixup_chains \
                    repack/*.o -lSystem \
                    -o $out/usr/lib/libpd_virgl_shim.dylib
                  cp src/Libraries/PDVirglShim/include/pd_virgl_shim.h $out/include/
                  runHook postInstall
                '';
              });
  screenshot = self.utilityApp { appName = "Screenshot"; appDir = "Screenshot"; installDir = "Applications/Utilities"; iconSvg = "screenshot.svg"; description = "PureDarwin Screenshot: capture the screen or a selection"; };
  symptomReporter = (self.mkPureDarwin {
                pname = "puredarwin-symptomreporter";
                # libSystem's headers and link stub only, an edit to its code leaves this alone
                prebuiltLibSystem = self.libSystemForLink;
                libSystemHeadersOnly = true;
                src = self.symptomReporterSource;
                buildTargets = [ "SymptomReporter" ];
                enableProjects = false;
                enableKernel = false;
                enableUserspace = false;
                installUserland = false;
                installKernel = false;
                extraCmakeFlags = [
                  "-DPUREDARWIN_ENABLE_SYMPTOMREPORTER=ON"
                ];
              }).overrideAttrs (old: {
                installPhase = ''
                  runHook preInstall
                  fw="$out/System/Library/PrivateFrameworks/SymptomReporter.framework"
                  mkdir -p "$fw/Versions/A/Headers"
                  cp build-nix/src/Libraries/SymptomReporter/libSymptomReporter.dylib \
                    "$fw/Versions/A/SymptomReporter"
                  cp -a src/Libraries/SymptomReporter/include/SymptomReporter/. \
                    "$fw/Versions/A/Headers/"
                  ln -s A "$fw/Versions/Current"
                  ln -s Versions/Current/SymptomReporter "$fw/SymptomReporter"
                  ln -s Versions/Current/Headers "$fw/Headers"
                  mkdir -p "$out/include"
                  cp -a src/Libraries/SymptomReporter/include/SymptomReporter "$out/include/"
                  runHook postInstall
                '';
              });
  systemConfiguration = self.mkSystemConfiguration {
                libSystem = self.libSystemForLink;
                corefoundation = self.corefoundation;
                libobjc = self.libobjc;
                security = self.security;
                iokit = self.iokit;
                symptomReporter = self.symptomReporter;
              };
  tcc = self.mkPureDarwin {
              pname = "puredarwin-tcc";
              src = self.userlandSourceFor "puredarwin-tcc-source" [ "CLI/Dev/tcc" ];
              buildTargets = [ "tcc" ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              enableTcc = true;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
            };
  # Apache NimBLE (Apache-2.0), the Bluetooth LE host pdbluetoothd runs, unchanged
  nimbleSrc = pkgs.fetchFromGitHub {
    owner = "apache";
    repo = "mynewt-nimble";
    rev = "3a0c45411138c852bfc80f20ee54947e369b89b2";
    sha256 = "1dlya5yjs256s2a7kvx45znb6zr1ykyy63c3p24w0r73nrqb7q3v";
  };
  # Mbed TLS, used under Apache-2.0 (it is Apache-2.0 OR GPL-2.0-or-later): AES-CMAC and P-256 for pairing
  mbedtlsSrc = pkgs.fetchFromGitHub {
    owner = "Mbed-TLS";
    repo = "mbedtls";
    rev = "mbedtls-3.6.8";
    sha256 = "03jmjdg94x4gm5s50wv4j86xm5sjsp6al646wy8hs413fakab8lb";
  };
  # the Bluetooth LE host for HID devices and its btutil, with the licences of what they are built from
  bluetooth = (self.mkPureDarwin {
              pname = "puredarwin-bluetooth";
              src = self.userlandSourceFor "puredarwin-bluetooth-source" [ "Daemons/pdbluetoothd" ];
              buildTargets = [ "pdbluetoothd" "btutil" ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              installUserland = false;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
              extraCmakeFlags = [
                "-DPD_NIMBLE_DIR=${self.nimbleSrc}"
                "-DPD_MBEDTLS_DIR=${self.mbedtlsSrc}"
              ];
            }).overrideAttrs (old: {
              # IOHIDResource makes HID devices only for a process holding this entitlement
              nativeBuildInputs = (old.nativeBuildInputs or [ ]) ++ [ pkgs.ldid ];
              postInstall = (old.postInstall or "") + ''
                # the bond gate's test, on the build host: a failure fails the build
                ${pkgs.stdenv.cc}/bin/cc -std=c11 -I ${../../src/Tests/pdbluetoothd} -I ${../../src/Userspace/Daemons/pdbluetoothd} \
                  ${../../src/Tests/pdbluetoothd/bondgate_test.c} ${../../src/Userspace/Daemons/pdbluetoothd/bondgate.c} -o bondgate_test
                ./bondgate_test
                d=build-nix/src/Userspace/Daemons/pdbluetoothd
                install -Dm755 "$(find $d -type f -name pdbluetoothd -perm -0100 | head -n 1)" $out/usr/sbin/pdbluetoothd
                ldid -S${../../src/Userspace/Daemons/pdbluetoothd/pdbluetoothd.entitlements} $out/usr/sbin/pdbluetoothd
                install -Dm755 "$(find $d -type f -name btutil -perm -0100 | head -n 1)" $out/usr/bin/btutil
                install -Dm644 ${../../src/Userspace/Daemons/pdbluetoothd/org.puredarwin.pdbluetoothd.plist} \
                  $out/System/Library/LaunchDaemons/org.puredarwin.pdbluetoothd.plist
                install -Dm644 ${self.nimbleSrc}/LICENSE $out/usr/share/doc/pdbluetoothd/LICENSE.nimble
                install -Dm644 ${self.nimbleSrc}/NOTICE $out/usr/share/doc/pdbluetoothd/NOTICE.nimble
                install -Dm644 ${self.mbedtlsSrc}/LICENSE $out/usr/share/doc/pdbluetoothd/LICENSE.mbedtls
              '';
            });
  text-editor = self.utilityApp { appName = "Text Editor"; appDir = "TextEditor"; iconSvg = "texteditor.svg"; description = "PureDarwin Text Editor: plain text documents"; };
  userland = (self.mkPureDarwin {
              pname = "puredarwin-userland";
              src = self.userlandSource;
              buildTargets = [ "sw_vers" "doubleagentd" "ps" "killall" "pkill" "mkfile" "sync" "sysctl" "vm_stat" "hostinfo" "dmesg" "purge" "cpuctl" "mean" "reboot" "halt" "poweroff" "shutdown" "netsetup" "wslinit" "ping" "ntpd" "ntpq" "sntp" "netstat" "ifconfig" "wifiutil" "startx" "mousemon" "mount" "umount" "ext4tool" "ext4_util" "hfs_util" "msdos_util" "apfs_util" "mdnsd" "pdpowerd" "pd-dmesg-save" "pdkext" "drmprobe" "lsof" "lspci" "ip" "sh" "gpt" "sandbox-exec" ]
                # shell_cmds (+ tsort/uuencode/uudecode)
                ++ [ "basename" "chown" "dirname" "echo" "false" "getopt" "hostname" "jot" "kill" "logname" "mktemp" "nice" "nohup" "passwd" "printenv" "pwd" "renice" "seq" "shlock" "sleep" "tee" "test_cmd" "true" "tsort" "uname" "yes" "uuencode" "uudecode" ]
                # text_cmds
                ++ [ "banner" "cat" "colrm" "comm" "cut" "expand" "fold" "head" "lam" "look" "nl" "paste" "rev" "split" "tail" "tr" "unexpand" "uniq" "wc" ]
                # the rest of the macOS command line from Apple's text_cmds, shell_cmds, file_cmds, misc_cmds and adv_cmds
                ++ [ "col" "column" "csplit" "ed" "fmt" "join" "pr" "rs" "sed" "sort" "vis" "unvis" "base64"
                  "date" "xargs" "hexdump" "script" "whereis" "lockf" "what" "who" "uptime"
                  "stat" "chflags" "mkfifo" "xattr" "pax" "units" "finger" ]
                ++ [ "puredarwingop_drv" "puredarwininput_drv" ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
              xorgDriverIncludes = [
                "${self.xorg}/usr/include/xorg"
                "${self.xorg}/usr/include"
                "${lib.getDev pkgs.xorgproto}/include"
                "${self.pixman}/include/pixman-1"
              ];
            }).overrideAttrs (old: {
              # the kernel only takes an aux KC from a process holding this entitlement
              nativeBuildInputs = (old.nativeBuildInputs or [ ]) ++ [ pkgs.ldid ];
              postInstall = (old.postInstall or "") + ''
                ldid -S${../../src/Userspace/CLI/System/pdkext/pdkext.entitlements} "$out"/usr/sbin/pdkext
                # lspci's vendor and device names. pci.ids is BSD-3-Clause OR GPL-2.0-or-later, shipped under BSD-3
                install -Dm644 ${pkgs.hwdata}/share/hwdata/pci.ids "$out"/usr/share/misc/pci.ids
              '';
            });
  userlandNox = self.mkPureDarwin {
              pname = "puredarwin-userland-nox";
              src = self.userlandSource;
              buildTargets = [ "sw_vers" "doubleagentd" "ps" "killall" "pkill" "mkfile" "sync" "sysctl" "vm_stat" "hostinfo" "dmesg" "purge" "cpuctl" "mean" "reboot" "halt" "poweroff" "shutdown" "netsetup" "wslinit" "ping" "ntpd" "ntpq" "sntp" "netstat" "ifconfig" "wifiutil" "startx" "mousemon" "mount" "umount" "ext4tool" "ext4_util" "hfs_util" "msdos_util" "apfs_util" "mdnsd" "pdpowerd" "pd-dmesg-save" "pdkext" "drmprobe" "lsof" "lspci" "ip" "sh" "gpt" "sandbox-exec" ]
                ++ [ "basename" "chown" "dirname" "echo" "false" "getopt" "hostname" "jot" "kill" "logname" "mktemp" "nice" "nohup" "passwd" "printenv" "pwd" "renice" "seq" "shlock" "sleep" "tee" "test_cmd" "true" "tsort" "uname" "yes" "uuencode" "uudecode" ]
                ++ [ "banner" "cat" "colrm" "comm" "cut" "expand" "fold" "head" "lam" "look" "nl" "paste" "rev" "split" "tail" "tr" "unexpand" "uniq" "wc" ]
                # the rest of the macOS command line, as in userland above
                ++ [ "col" "column" "csplit" "ed" "fmt" "join" "pr" "rs" "sed" "sort" "vis" "unvis" "base64"
                  "date" "xargs" "hexdump" "script" "whereis" "lockf" "what" "who" "uptime"
                  "stat" "chflags" "mkfifo" "xattr" "pax" "units" "finger" ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
            };
  xkeyboardConfig = pkgs.runCommand "puredarwin-xkeyboard-config" { meta.license = pkgs.xkeyboard_config.meta.license; } ''
                mkdir -p "$out/usr/share"
                cp -a ${pkgs.xkeyboard_config}/share/X11 "$out/usr/share/X11"
                chmod -R u+w "$out/usr/share/X11"
                cp -a ${pkgs.xkeyboard_config}/share/xkeyboard-config-2 "$out/usr/share/xkeyboard-config-2"
                chmod -R u+w "$out/usr/share/xkeyboard-config-2"
                if [ -L "$out/usr/share/X11/xkb" ]; then
                  rm "$out/usr/share/X11/xkb"
                  cp -a "$out/usr/share/xkeyboard-config-2" "$out/usr/share/X11/xkb"
                  chmod -R u+w "$out/usr/share/X11/xkb"
                fi
              '';
  # libX11's locale data, under libX11's own licence
  xlibLocale = pkgs.runCommand "puredarwin-libx11-locale" { meta.license = pkgs.libX11.meta.license; } ''
                mkdir -p "$out/usr/share/X11"
                cp -a ${pkgs.libX11}/share/X11/locale "$out/usr/share/X11/locale"
                chmod -R u+w "$out/usr/share/X11/locale"
              '';
}
