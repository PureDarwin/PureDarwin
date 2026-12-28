# apple.nix - Apple's frameworks and the PureDarwin ones in their place, a part of packages.nix
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage, appkitRebuild, ... }:

{
  akff-test = callPackage ../../pkgs/apple/akff-test.nix {
    src = ../../../src/Tests/appkit-ff;
  };
  appFrameworks = callPackage ../../pkgs/apple/app-frameworks.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    zlibHeaders = pkgs.zlib.dev;
    vulkanHeaders = pkgs.vulkan-headers;
    libvaHeaders = pkgs.libva-minimal.dev;
    srcs = {
                    CoreMedia = ../../../src/Frameworks/CoreMedia;
                    UniformTypeIdentifiers = ../../../src/Frameworks/UniformTypeIdentifiers;
                    GSS = ../../../src/Frameworks/GSS;
                    ColorSync = ../../../src/Frameworks/ColorSync;
                    WebKit = ../../../src/Frameworks/WebKit;
                    libcompression = ../../../src/Libraries/libcompression;
                    ImageIO = ../../../src/Frameworks/ImageIO;
                    UserNotifications = ../../../src/Frameworks/UserNotifications;
                    ScreenCaptureKit = ../../../src/Frameworks/ScreenCaptureKit;
                    GameKit = ../../../src/Frameworks/GameKit;
                    GameController = ../../../src/Frameworks/GameController;
                    ForceFeedback = ../../../src/Frameworks/ForceFeedback;
                    OpenAL = ../../../src/Frameworks/OpenAL;
                    CoreHaptics = ../../../src/Frameworks/CoreHaptics;
                    ModelIO = ../../../src/Frameworks/ModelIO;
                    VideoToolbox = ../../../src/Frameworks/VideoToolbox;
                    AVFoundation = ../../../src/Frameworks/AVFoundation;
                    MediaPlayer = ../../../src/Frameworks/MediaPlayer;
                    CoreMIDI = ../../../src/Frameworks/CoreMIDI;
                    AuthenticationServices = ../../../src/Frameworks/AuthenticationServices;
                    LocalAuthentication = ../../../src/Frameworks/LocalAuthentication;
                    CoreLocation = ../../../src/Frameworks/CoreLocation;
                    Vision = ../../../src/Frameworks/Vision;
                    ServiceManagement = ../../../src/Frameworks/ServiceManagement;
                    IOBluetooth = ../../../src/Frameworks/IOBluetooth;
                    Accessibility = ../../../src/Frameworks/Accessibility;
                    AddressBook = ../../../src/Frameworks/AddressBook;
                    HIServices = ../../../src/Frameworks/HIServices;
                    libcups = ../../../src/Libraries/libcups;
                    libstdcxx = ../../../src/Libraries/libstdcxx-compat;
                    Accelerate = ../../../src/Frameworks/Accelerate;
                    AVFAudio = ../../../src/Frameworks/AVFAudio;
                    CoreBluetooth = ../../../src/Frameworks/CoreBluetooth;
                    CoreImage = ../../../src/Frameworks/CoreImage;
                    CoreMediaIO = ../../../src/Frameworks/CoreMediaIO;
                    PDUSBVideo = ../../../src/Kernel/Extensions/Media/PDUSBVideo;
                    CoreML = ../../../src/Frameworks/CoreML;
                    CoreSpotlight = ../../../src/Frameworks/CoreSpotlight;
                    Intents = ../../../src/Frameworks/Intents;
                    Photos = ../../../src/Frameworks/Photos;
                    QTKit = ../../../src/Frameworks/QTKit;
                    GLKit = ../../../src/Frameworks/GLKit;
                    CloudKit = ../../../src/Frameworks/CloudKit;
                    Contacts = ../../../src/Frameworks/Contacts;
                    MetricKit = ../../../src/Frameworks/MetricKit;
                    AGL = ../../../src/Frameworks/AGL;
                    EventKit = ../../../src/Frameworks/EventKit;
                    NetworkExtension = ../../../src/Frameworks/NetworkExtension;
                    FinderSync = ../../../src/Frameworks/FinderSync;
                    Speech = ../../../src/Frameworks/Speech;
                    CallKit = ../../../src/Frameworks/CallKit;
                    ScriptingBridge = ../../../src/Frameworks/ScriptingBridge;
                    AVKit = ../../../src/Frameworks/AVKit;
                    PDFKit = ../../../src/Frameworks/PDFKit;
                    SpriteKit = ../../../src/Frameworks/SpriteKit;
                    CoreWLAN = ../../../src/Frameworks/CoreWLAN;
                    CryptoTokenKit = ../../../src/Frameworks/CryptoTokenKit;
                    MediaAccessibility = ../../../src/Frameworks/MediaAccessibility;
                    ImageCaptureCore = ../../../src/Frameworks/ImageCaptureCore;
                    Network = ../../../src/Frameworks/Network;
                    PCSC = ../../../src/Frameworks/PCSC;
                    Quartz = ../../../src/Frameworks/Quartz;
                    OSAKit = ../../../src/Frameworks/OSAKit;
                    ExceptionHandling = ../../../src/Frameworks/ExceptionHandling;
                    JavaRuntimeSupport = ../../../src/Frameworks/JavaRuntimeSupport;
                    QuickLookThumbnailing = ../../../src/Frameworks/QuickLookThumbnailing;
                    OpenDirectory = ../../../src/Frameworks/OpenDirectory;
                    SafariServices = ../../../src/Frameworks/SafariServices;
                    SecurityInterface = ../../../src/Frameworks/SecurityInterface;
                    SecurityFoundation = ../../../src/Frameworks/SecurityFoundation;
                    MediaToolbox = ../../../src/Frameworks/MediaToolbox;
                    QuickLookUI = ../../../src/Frameworks/QuickLookUI;
                    StoreKit = ../../../src/Frameworks/StoreKit;
                    WidgetKit = ../../../src/Frameworks/WidgetKit;
                    LocalAuthenticationEmbeddedUI = ../../../src/Frameworks/LocalAuthenticationEmbeddedUI;
                    SkyLight = ../../../src/Frameworks/SkyLight;
                    CoreAnalytics = ../../../src/Frameworks/CoreAnalytics;
                    RecapPerformanceTesting = ../../../src/Frameworks/RecapPerformanceTesting;
                  };
  };
  appkit = callPackage ../../pkgs/apple/appkit.nix {
    src = ../../../src/Frameworks/AppKit;
    appleSdk = pkgs.appleSdk;
    fetchFromGitHub = pkgs.fetchFromGitHub;
    librsvg = pkgs.librsvg;
  };
  # AppKit's headers and a tbd of its exports, what packages that only compile and link against AppKit take in place of
  # appkit, so a change inside AppKit does not rebuild them (nix/pkgs/apple/appkit-sdk)
  appkit-sdk = callPackage ../../pkgs/apple/appkit-sdk {
    src = ../../../src/Frameworks/AppKit;
  };
  # fails when appkit-sdk's export list and the built AppKit disagree, the flake check appkit-sdk
  appkit-sdk-check = callPackage ../../pkgs/apple/appkit-sdk/check.nix { };
  # dev only, AppKit's compile and link commands and the bundle pd-rebuild replays them from inside a VM
  appkit-rebuild-recipe = (appkitRebuild self).recipe;
  appkit-dev-bundle = (appkitRebuild self).devBundle;
  asset-catalog-test = callPackage ../../pkgs/apple/asset-catalog-test.nix {
    src = ../../../src/Tests/asset-catalog;
    inherit (pkgs) lzfse zlib;
  };
  applicationservices = callPackage ../../pkgs/apple/applicationservices.nix {
    src = ../../../src/Frameworks/ApplicationServices;
  };
  argon-gfx-test = callPackage ../../pkgs/apple/argon-gfx-test.nix {
    src = ../../../src/Tests/argon-gfx;
  };
  layerwin-test = callPackage ../../pkgs/apple/layerwin-test.nix {
    src = ../../../src/Tests/layerwin;
  };
  scroller-test = callPackage ../../pkgs/apple/scroller-test.nix {
    src = ../../../src/Tests/scroller;
  };
  xpcrole-test = callPackage ../../pkgs/apple/xpcrole-test.nix {
    src = ../../../src/Tests/xpcrole;
  };
  appinstall-test = callPackage ../../pkgs/apple/appinstall-test.nix {
    src = ../../../src/Tests/appinstall;
  };
  avx512-test = callPackage ../../pkgs/apple/avx512-test.nix {
    src = ../../../src/Tests/avx512;
  };
  textwrap-test = callPackage ../../pkgs/apple/textwrap-test.nix {
    src = ../../../src/Tests/textwrap;
  };
  dashstroke-test = callPackage ../../pkgs/apple/dashstroke-test.nix {
    src = ../../../src/Tests/dashstroke;
  };
  nsgradient-test = callPackage ../../pkgs/apple/nsgradient-test.nix {
    src = ../../../src/Tests/nsgradient;
  };
  imagefocus-test = callPackage ../../pkgs/apple/imagefocus-test.nix {
    src = ../../../src/Tests/imagefocus;
  };
  librosetta = callPackage ../../pkgs/apple/librosetta.nix {
    src = ../../../src/Libraries/libRosetta;
  };
  libmobilegestalt = callPackage ../../pkgs/apple/libmobilegestalt.nix {
    src = ../../../src/Libraries/libMobileGestalt;
  };
  applesysteminfo = callPackage ../../pkgs/apple/applesysteminfo.nix {
    src = ../../../src/Frameworks/AppleSystemInfo;
  };
  mobileasset = callPackage ../../pkgs/apple/mobileasset.nix {
    src = ../../../src/Frameworks/MobileAsset;
  };
  mobiledevice = callPackage ../../pkgs/apple/mobiledevice.nix {
    src = ../../../src/Frameworks/MobileDevice;
  };
  automationmode = callPackage ../../pkgs/apple/automationmode.nix {
    src = ../../../src/Frameworks/AutomationMode;
  };
  packagekit = callPackage ../../pkgs/apple/packagekit.nix {
    src = ../../../src/Frameworks/PackageKit;
  };
  buttonmetrics-test = callPackage ../../pkgs/apple/buttonmetrics-test.nix {
    src = ../../../src/Tests/buttonmetrics;
  };
  nsalert-test = callPackage ../../pkgs/apple/nsalert-test.nix {
    src = ../../../src/Tests/nsalert;
  };
  statusitem-test = callPackage ../../pkgs/apple/statusitem-test.nix {
    src = ../../../src/Tests/statusitem;
  };
  asmjit-test = callPackage ../../pkgs/apple/asmjit-test.nix {
    appleSdk = pkgs.appleSdk;
  };
  audiotoolbox = callPackage ../../pkgs/apple/audiotoolbox.nix {
    ffmpegHeaders = pkgs.ffmpeg.dev;
    src = ../../../src/Frameworks/AudioToolbox;
    coreAudioSrc = ../../../src/Frameworks/CoreAudio;
  };
  javascriptcore = callPackage ../../pkgs/apple/javascriptcore.nix {
    src = ../../../src/Frameworks/JavaScriptCore;
    quickjsSrc = ../../../src/ThirdParty/quickjs;
    appleSdk = pkgs.appleSdk;
  };
  openal = callPackage ../../pkgs/apple/openal.nix {
    openal = pkgs.openal;
    ioAudioTypes = ../../../src/Kernel/Extensions/Audio/IOAudioFamily/IOAudioTypes.h;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
    appleSdk = pkgs.appleSdk;
  };
  carbon = callPackage ../../pkgs/apple/carbon.nix {
    src = ../../../src/Frameworks/Carbon;
  };
  certificates-bundle = callPackage ../../pkgs/apple/certificates-bundle.nix {
    src = ../../../src/Libraries/Security/certificates;
    openssl = pkgs.openssl;
  };
  cg-ff-tests = callPackage ../../pkgs/apple/cg-ff-tests.nix {
    src = ../../../src/Tests/cg-ff;
  };
  o2gles-tests = callPackage ../../pkgs/apple/o2gles-tests.nix {
    src = ../../../src/Tests/o2gles;
  };
  cocoa = callPackage ../../pkgs/apple/cocoa.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    src = ../../../src/Frameworks/Cocoa;
  };
  coreaudiod = callPackage ../../pkgs/apple/coreaudiod.nix { };
  crashreporterd = callPackage ../../pkgs/apple/crashreporterd.nix { };
  crashtest = callPackage ../../pkgs/apple/crashtest.nix { };
  coredata = callPackage ../../pkgs/apple/coredata.nix {
    src = ../../../src/Frameworks/CoreData;
    appleSdk = pkgs.appleSdk;
  };
  corefoundation = callPackage ../../pkgs/apple/corefoundation.nix {
    src = "${self.coreFoundationSource}/src/Frameworks/CoreFoundation";
    pdCompatInclude = "${self.coreFoundationSource}/src/Libraries/libSystem/libc/pd-compat-include";
    foundationSrc = "${self.foundationSource}/src/Frameworks/Foundation";
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  coregraphics = callPackage ../../pkgs/apple/coregraphics.nix {
    src = ../../../src/Frameworks/CoreGraphics;
    appleSdk = pkgs.appleSdk;
  };
  coreservices = callPackage ../../pkgs/apple/coreservices.nix {
    src = self.coreServicesSource;
    appleSdk = pkgs.appleSdk;
  };
  coretext = callPackage ../../pkgs/apple/coretext.nix {
    freetype = self.freetype2;
    harfbuzz = self.harfbuzzNoxBuild;
    src = ../../../src/Frameworks/CoreText;
    appleSdk = pkgs.appleSdk;
  };
  corevideo = callPackage ../../pkgs/apple/corevideo.nix {
    src = ../../../src/Frameworks/CoreVideo;
    appleSdk = pkgs.appleSdk;
  };
  elfaot = callPackage ../../pkgs/apple/elfaot.nix { };
  elfaotDarwin = callPackage ../../pkgs/apple/elfaot-darwin.nix {
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  elftrans = callPackage ../../pkgs/apple/elftrans.nix {
    appleSdk = pkgs.appleSdk;
  };
  elftrans-stage = callPackage ../../pkgs/apple/elftrans-stage.nix {
    e2fsprogs = pkgs.e2fsprogs;
  };
  framework-compat = callPackage ../../pkgs/apple/framework-compat.nix {
    compatSrc = ../../../src/Libraries/FrameworkCompat;
  };
  tcl = callPackage ../../pkgs/apple/tcl.nix { };
  frameworks-ff-tests = callPackage ../../pkgs/apple/frameworks-ff-tests.nix {
    src = ../../../src/Tests/frameworks-ff;
  };
  icu = callPackage ../../pkgs/apple/icucore.nix {
    icuSrc = pkgs.icu.src;
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
  };
  iokit = callPackage ../../pkgs/apple/iokit.nix {
    appleSdk = pkgs.appleSdk;
  };
  iomediacheck = callPackage ../../pkgs/apple/iomediacheck.nix {
    appleSdk = pkgs.appleSdk;
  };
  dtrace = callPackage ../../pkgs/apple/dtrace.nix {
    appleSdk = pkgs.appleSdk;
    libcxxDylib = self.libcxxDylib;
    libzDylib = self.libzDylib;
    bison = pkgs.bison;
    flex = pkgs.flex;
  };
  ioreg = callPackage ../../pkgs/apple/ioreg.nix {
    appleSdk = pkgs.appleSdk;
  };
  iosurface = callPackage ../../pkgs/apple/iosurface.nix {
    src = ../../../src/Frameworks/IOSurface;
  };
  iosurface-tests = callPackage ../../pkgs/apple/iosurface-tests.nix {
    src = ../../../src/Frameworks/IOSurface/tests;
  };
  launchctl = callPackage ../../pkgs/apple/launchctl.nix {
    src = self.libSystemSource;
    appleSdk = pkgs.appleSdk;
  };
  launchd = callPackage ../../pkgs/apple/launchd.nix {
    src = self.libSystemSource;
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
  };
  libapfsrw = callPackage ../../pkgs/apple/libapfsrw.nix {
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  libxcselect = callPackage ../../pkgs/apple/libxcselect.nix {
    src = ../../../src/Libraries/libxcselect;
    appleSdk = pkgs.appleSdk;
  };
  libcxxDylib = callPackage ../../pkgs/apple/libcxx-dylib.nix {
    src = self.libcxxDylibSource;
    appleSdk = pkgs.appleSdk;
  };
  libcxxTest = callPackage ../../pkgs/apple/libcxx-test.nix {
    appleSdk = pkgs.appleSdk;
  };
  libcxxabiDylib = callPackage ../../pkgs/apple/libcxxabi-dylib.nix {
    src = self.libcxxDylibSource;
    appleSdk = pkgs.appleSdk;
  };
  libobjc = callPackage ../../pkgs/apple/libobjc.nix {
    src = self.objcSource;
    appleSdk = pkgs.appleSdk;
    compilerRt = null;
  };
  msdosCmds = callPackage ../../pkgs/apple/msdos-cmds.nix {
    appleSdk = pkgs.appleSdk;
  };
  objcTest = callPackage ../../pkgs/apple/objc-test.nix {
    appleSdk = pkgs.appleSdk;
  };
  onyx2d = callPackage ../../pkgs/apple/onyx2d.nix {
    src = ../../../src/Frameworks/Onyx2D;
    appleSdk = pkgs.appleSdk;
  };
  pcmplay = callPackage ../../pkgs/apple/pcmplay.nix {
    src = ../../../src/Userspace/Tests/pcmplay;
  };
  protocolBuffer = callPackage ../../pkgs/apple/protocolbuffer.nix {
    src = "${self.protocolBufferSource}/src/Libraries/ProtocolBuffer";
    appleSdk = pkgs.appleSdk;
  };
  quartzcore = callPackage ../../pkgs/apple/quartzcore.nix {
    src = ../../../src/Frameworks/QuartzCore;
    appleSdk = pkgs.appleSdk;
  };
  security = callPackage ../../pkgs/apple/security.nix {
    mkPureDarwinBuild = self.mkPureDarwin;
    openssl = self.opensslThreadsBuild;
    perl = pkgs.perl;
    src = self.securitySource;
  };
  swiftRuntime = callPackage ../../pkgs/apple/swift-runtime.nix {
    overlaySrc = ../../../src/Libraries/SwiftOverlays;
    objcApinotes = ../../../src/Libraries/objc4/runtime/Module/ObjectiveC.apinotes;
    dispatchModulemap = ../../../src/Libraries/libSystem/libdispatch/dispatch/darwin/module.modulemap;
    cfModulemap = ../../../src/Frameworks/CoreFoundation/Base.subproj/module.modulemap;
    combineSrc = ../../../src/Frameworks/Combine;
    appleSdk = pkgs.appleSdk;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  swiftFoundation = callPackage ../../pkgs/apple/swift-foundation.nix {
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
    python3 = pkgs.python3;
  };
  swiftTests = callPackage ../../pkgs/apple/swift-tests.nix {
    testSrc = ../../../src/Tests/Swift;
  };
  swiftuiSamples = callPackage ../../pkgs/apple/swiftui-samples.nix {
    testSrc = ../../../src/Tests/SwiftUI;
  };
  swiftSysroot = callPackage ../../pkgs/apple/swift-sysroot.nix {
    supplementalSrc = ../../../src/Libraries/SwiftSupplemental;
    python3 = pkgs.python3;
    overlaySrc = ../../../src/Libraries/SwiftOverlays;
    objcApinotes = ../../../src/Libraries/objc4/runtime/Module/ObjectiveC.apinotes;
    dispatchModulemap = ../../../src/Libraries/libSystem/libdispatch/dispatch/darwin/module.modulemap;
    cfModulemap = ../../../src/Frameworks/CoreFoundation/Base.subproj/module.modulemap;
    appleSdk = pkgs.appleSdk;
  };
  swiftFrameworks = callPackage ../../pkgs/apple/swift-frameworks.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    overlaySrc = ../../../src/Libraries/SwiftOverlays;
    supplementalSrc = ../../../src/Libraries/SwiftSupplemental;
    frameworksSrc = ../../../src/Libraries/SwiftFrameworks;
    python3 = pkgs.python3;
    mesa = self.mesaNox;
  };
  swiftFoundationOverlay = callPackage ../../pkgs/apple/swift-foundation-overlay.nix {
    overlaySrc = ../../../src/Libraries/SwiftOverlays;
    foundationSrc = ../../../src/Libraries/SwiftFoundation;
    patch = pkgs.gnupatch;
  };
  swiftSystem = callPackage ../../pkgs/apple/swift-system.nix { };
  swiftAppObjects = callPackage ../../pkgs/apple/swift-app-objects.nix {
    srcs = {
      Network = ../../../src/Frameworks/Network;
      StoreKit = ../../../src/Frameworks/StoreKit;
      WidgetKit = ../../../src/Frameworks/WidgetKit;
    };
  };
  cryptokit = callPackage ../../pkgs/apple/cryptokit.nix {
    src = ../../../src/Frameworks/CryptoKit;
  };
  appintents = callPackage ../../pkgs/apple/appintents.nix {
    src = ../../../src/Frameworks/AppIntents;
  };
  swiftui = callPackage ../../pkgs/apple/swiftui.nix {
    src = ../../../src/Frameworks/SwiftUI;
    mesa = self.mesaNox;
  };
  # Charts.framework, Swift Charts drawn with SwiftUI
  charts = callPackage ../../pkgs/apple/charts.nix {
    src = ../../../src/Frameworks/Charts;
    mesa = self.mesaNox;
  };
  swiftSupplemental = callPackage ../../pkgs/apple/swift-supplemental.nix {
    overlaySrc = ../../../src/Libraries/SwiftOverlays;
    supplementalSrc = ../../../src/Libraries/SwiftSupplemental;
    python3 = pkgs.python3;
  };
  systemStarter = callPackage ../../pkgs/apple/systemstarter.nix {
    src = self.libSystemSource;
    appleSdk = pkgs.appleSdk;
  };
  windowserver = callPackage ../../pkgs/apple/windowserver.nix {
    waylandScanner = pkgs.wayland-scanner;
    src = ../../../src/Frameworks/WindowServer;
    appleSdk = pkgs.appleSdk;
  };
  wirelessDiagnostics = callPackage ../../pkgs/apple/wirelessdiagnostics.nix {
    src = "${self.wirelessDiagnosticsSource}/src/Libraries/WirelessDiagnostics";
  };
  foundation = callPackage ../../pkgs/apple/foundation.nix {
    dnssdInclude = ../../../src/Libraries/mDNSResponder/mDNSShared;
    notifyInclude = ../../../src/Libraries/XPC/notify;
    src = "${self.foundationSource}/src/Frameworks/Foundation";
    appleSdk = pkgs.appleSdk;
  };
  openglFrameworkBuild = callPackage ../../pkgs/apple/opengl-framework.nix {
    mesa = self.mesaBuild;
    # those are of the Mesa without X11, the GLX backend needs GL/glx.h and the full libGL
    mesaHeaders = null;
    glu = self.gluBuild;
    libX11 = self.libX11SharedBuild;
    inherit (pkgs) xorgproto;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    src = ../../../src/Frameworks/OpenGL;
    appleSdk = pkgs.appleSdk;
  };
  openglFrameworkNox = self.openglFrameworkBuild.override {
                withX11 = false;
                mesa = self.mesaNox;
                inherit (self) mesaHeaders;
                glu = self.gluNox;
                libX11 = null; xorgproto = null; libXext = null;
                libxcb = null; libXau = null; libXdmcp = null;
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
                  "-DPUREDARWIN_COREFOUNDATION_PREFIX=${self.frameworkStubs.corefoundation}"
                  "-DPUREDARWIN_IOKIT_PREFIX=${self.frameworkStubs.iokit}"
                  "-DPUREDARWIN_SECURITY_PREFIX=${self.frameworkStubs.security}"
                  "-DPUREDARWIN_SYSTEMCONFIGURATION_PREFIX=${self.frameworkStubs.systemConfiguration}"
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
                  "-DPUREDARWIN_COREFOUNDATION_PREFIX=${self.frameworkStubs.corefoundation}"
                  "-DPUREDARWIN_LIBOBJC_PREFIX=${self.frameworkStubs.libobjc}"
                  "-DPUREDARWIN_FOUNDATION_PREFIX=${self.frameworkStubs.foundation}"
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
  libpmenergy = callPackage ../../pkgs/apple/libpmenergy.nix { };
  libsandbox = callPackage ../../pkgs/apple/libsandbox.nix {
    src = ../../../src/Libraries/libsandbox;
    appleSdk = pkgs.appleSdk;
  };
  kerberos = callPackage ../../pkgs/apple/kerberos.nix {
    src = ../../../src/Frameworks/Kerberos;
    appleSdk = pkgs.appleSdk;
  };
  opencl = callPackage ../../pkgs/apple/opencl.nix {
    inherit (pkgs) khronos-ocl-icd-loader opencl-headers;
    appleSdk = pkgs.appleSdk;
  };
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
                corefoundation = self.frameworkStubs.corefoundation;
                libobjc = self.frameworkStubs.libobjc;
                security = self.frameworkStubs.security;
                iokit = self.frameworkStubs.iokit;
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
}
