# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Source trees for the components built from this repository, plus the
# upstream tarballs that need patching before use.
#
# sourceWith filters the repo down to just the prefixes a component needs, so
# editing an unrelated file does not invalidate its build.
{ frameworkHeadersOnly
, lib
, libSystemSourcePaths
, sourceWith
, sourceWithExtraFilter
}:

let
  # the host tools a build configures under tools/CMakeLists.txt, the rest of tools/ is scripts and
  # test tooling no build reads, so editing them rebuilds nothing
  buildTools = [
    "tools/CMakeLists.txt"
    "tools/cctools"
    "tools/dtrace_ctf"
    "tools/mig"
    "tools/unifdef"
    "tools/xar"
  ];
  # Every consumer that pulls in src/Kernel/xnu/osfmk (directly, or via
  # libSystemSourcePaths) uses it purely as a header search path (-I), never
  # as compiled sources - grep confirms no CMakeLists.txt under src/Libraries
  # or src/Userspace adds osfmk/*.c to target_sources (only kernelSource and
  # kextsSource, which are left untouched, actually compile it). Stripping
  # implementation files from osfmk here means an unrelated kernel-only
  # change (e.g. osfmk/ipc/ipc_policy.c) doesn't invalidate every downstream
  # userland derivation that transitively pulls in one of these sources.
  # filter predicates run once per file, so they compare strings with primops, lib.hasPrefix, lib.hasSuffix and
  # lib.removePrefix go through warnIf and currying on every call
  startsWith = pre: s: builtins.substring 0 (builtins.stringLength pre) s == pre;
  endsWith = suf: s:
    let n = builtins.stringLength s; m = builtins.stringLength suf; in
    n >= m && builtins.substring (n - m) m s == suf;
  osfmkImplExts = [ ".c" ".cpp" ".cc" ".m" ".mm" ".s" ".S" ];
  stripOsfmkImpl = src:
    let
      # nested filters are handed paths under the original root, so strip that prefix
      root = "${toString src.origSrc}/";
      rootLen = builtins.stringLength root;
    in
    lib.cleanSourceWith {
      inherit src;
      filter = path: type:
        let
          p = toString path;
          rel = if startsWith root p then builtins.substring rootLen (builtins.stringLength p) p else p;
          isOsfmkImpl =
            type == "regular"
            && startsWith "src/Kernel/xnu/osfmk/" rel
            && builtins.any (ext: endsWith ext rel) osfmkImplExts;
        in
          !isOsfmkImpl;
    };
  # The frameworks built against the libSystem link stub (build.nix libSystemHeadersOnly) read their own
  # directories whole and only the headers, scripts and .defs of everything else, so an edit to the code of
  # libSystem, CoreFoundation or the kernel rebuilds none of them
  implementationExts = osfmkImplExts ++ [ ".cxx" ".swift" ];
  isImplementation = rel: builtins.any (ext: endsWith ext rel) implementationExts;
  linkSideSource = name: own: headerSide:
    let
      ownSet = builtins.listToAttrs (map (n: { name = n; value = true; }) own);
      underOwn = r: ownSet ? ${r} || (let d = dirOf r; in d != "." && underOwn d);
    in
    sourceWithExtraFilter name (own ++ headerSide)
      (rel: type: type != "regular" || !(isImplementation rel) || underOwn rel);
  kernelSource = sourceWith "puredarwin-kernel-source" ([
    "projects"
    "src/Kernel/CMakeLists.txt"
    "src/Kernel/xnu"
    "src/Kernel/libfirehose_kernel"
    "src/Libraries/CMakeLists.txt"
    "src/Libraries/AvailabilityVersions"
    "src/Libraries/libSystem/CMakeLists.txt"
    "src/Libraries/libSystem/libplatform"
    "src/Libraries/libSystem/pthread"
  ] ++ buildTools);
  libSystemSource = stripOsfmkImpl (sourceWithExtraFilter "puredarwin-libsystem-source" libSystemSourcePaths frameworkHeadersOnly);
  kextsSource = sourceWith "puredarwin-kexts-source" ([
    "projects"
    "src/Kernel/CMakeLists.txt"
    "src/Kernel/xnu/EXTERNAL_HEADERS"
    "src/Kernel/Extensions"
    "src/Kernel/fbsdkpi"
    "src/Kernel/libkmod"
    "src/Kernel/xnu"
    "src/Kernel/libfirehose_kernel"
    "src/Libraries"
  ] ++ buildTools);
  fs = lib.fileset;
  headersIn = dir: fs.fileFilter (f: f.hasExt "h") dir;
  # xnu without the .c, .cpp and .s files its header install never reads
  xnuHeaderTree = fs.difference ../src/Kernel/xnu (fs.unions (map
    (d: fs.fileFilter (f: f.hasExt "c" || f.hasExt "cpp" || f.hasExt "s") (../src/Kernel/xnu + "/${d}"))
    [ "osfmk" "bsd" "iokit" "libkern" "libsa" "pexpert" "security" "san" ]));
  # what xnu_headers.extproj reads, so a kernel .c edit leaves the headers alone
  xnuHeadersSource = fs.toSource {
    root = ../.;
    fileset = fs.unions (map (t: ../. + "/${t}") buildTools ++ [
      ../CMakeLists.txt
      ../src/CMakeLists.txt
      ../cmake
      ../src/Kernel/CMakeLists.txt
      xnuHeaderTree
      ../src/Kernel/libfirehose_kernel
      ../src/Libraries/CMakeLists.txt
      ../src/Libraries/AvailabilityVersions
      ../src/Libraries/libSystem/CMakeLists.txt
      ../src/Libraries/libSystem/libplatform
      ../src/Libraries/libSystem/pthread
    ]);
  };
  # the kexts with PUREDARWIN_KEXTS_ONLY and prebuilt xnu headers: xnu and the libraries as headers only
  kextsOnlyFiles = fs.unions [
    ../CMakeLists.txt
    ../src/CMakeLists.txt
    ../cmake
    ../src/Kernel/CMakeLists.txt
    ../src/Kernel/libkmod
    ../src/Kernel/xnu/CMakeLists.txt
    ../src/Kernel/xnu/EXTERNAL_HEADERS
    (headersIn ../src/Kernel/xnu)
    ../src/Libraries/CMakeLists.txt
    ../src/Libraries/AvailabilityVersions
    ../src/Libraries/libSystem/pthread/CMakeLists.txt
    ../src/Libraries/libSystem/pthread/include
    ../src/Libraries/libSystem/pthread/private
  ];
  kextsOnlySource = fs.toSource {
    root = ../.;
    fileset = fs.unions [
      kextsOnlyFiles
      ../projects
      ../src/Kernel/Extensions
      ../src/Kernel/fbsdkpi
      (headersIn ../src/Libraries/libsandbox)
      ../src/Libraries/PDSurface/include
    ];
  };
  # the headers and shared ABI files a userland program may include, each package adds only its own
  # src/Userspace directories, so editing an app leaves the command line tools and the Mesa shim alone
  userlandCommon = [
    # pkill uses os_assert from libc's private os/assumes.h, which includes _simple.h
    "src/Libraries/libSystem/libc/os/assumes.h"
    # vis and pax build libc's vis.c and sort its heapsort.c, PureDarwin libc does not export them yet
    "src/Libraries/libSystem/libc/gen/FreeBSD/vis.c"
    "src/Libraries/libSystem/libc/stdlib/FreeBSD/heapsort.c"
    "src/Libraries/libSystem/libplatform/private/_simple.h"
    # nohup detaches from the console session through _vprocmgr_detach_from_console;
    # vproc_priv.h is private and not in the SDK.
    "src/Libraries/XPC/libxpc/include"
    "src/Kernel/xnu/osfmk"
    # ping(8) from network_cmds needs <netinet/ip_var.h>,
    # <netinet/in_systm.h>, <netinet/ip_icmp.h> and the SO_TC_* socket
    # options in <sys/socket.h>'s PRIVATE block.
    "src/Kernel/xnu/bsd"
    "src/Libraries/IOKit"
    "src/Libraries/PDGOP"
    "src/Libraries/libSystem/libmalloc/compat-include"
    "src/Libraries/libSystem/libsystem_kernel/mach"
    # 3D user-client ABI header, shared with the IOVirtIOGPU kext, used
    # used by the pd-virgl-shim static lib the Mesa winsys links.
    "src/Kernel/Extensions/VirtIO/IOVirtIOGPU/IOVirtIOGPU3DShared.h"
    # the PDPowerVR user-client uAPI header, shared with the kext, used by the
    # puredarwingop DDX's scanout path (pdscanout.c).
    "src/Kernel/Extensions/Graphics/PDPowerVR/include/pd_pvr_uapi.h"
    # the apple80211 request ABI, shared with IO80211Family, used by wifiutil
    "src/Kernel/Extensions/Wireless/IO80211Family/apple80211_ioctl.h"
    # sandbox-exec builds libsandbox's SBPL compiler into itself
    "src/Libraries/libsandbox/sbpl.c"
    "src/Libraries/libsandbox/sbpl.h"
    "src/Libraries/libsandbox/sandbox_profile.h"
    # the PDUSBBluetooth user-client ABI, shared with the kext, used by pdbluetoothd
    "src/Kernel/Extensions/Wireless/PDUSBBluetooth/PDBluetoothHCI.h"
    "src/Libraries/CommonCrypto/include"
    # plain-C virgl shim (built into a static archive for Mesa's libGL)
    "src/Libraries/PDVirglShim"
    # mdnsd is built from src/Userspace/Daemons/mdnsd but its sources are
    # vendored alongside the libdns_sd client.
    "src/Libraries/mDNSResponder"
    "src/Userspace/CMakeLists.txt"
    "tools/mig"
  ];
  userlandSourceFor = name: dirs: stripOsfmkImpl (sourceWith name
    (userlandCommon ++ map (d: "src/Userspace/${d}") dirs));
  # the command line tools and daemons, the Argon apps build from their own directories
  userlandSource = userlandSourceFor "puredarwin-userland-source" [ "CLI" "Daemons" "Tests" "Argon/X11" ];
  cctoolsSource = stripOsfmkImpl (sourceWith "puredarwin-cctools-source" ([
    "src/Kernel/xnu/osfmk"
    "src/Libraries/IOKit"
    "src/Libraries/PDGOP"
    "src/Libraries/libSystem/libmalloc/compat-include"
    "src/Libraries/libSystem/libsystem_kernel/mach"
    "src/Libraries/libcxx/include"
    # the hand-resolved __config_site every libc++ header needs
    "src/Libraries/libcxxabi/config"
    # cxxabi.h, which ld64 includes directly
    "src/Libraries/libcxxabi/include"
    # corecrypto headers come from the corecrypto-src flake input, build.nix passes PD_CORECRYPTO_DIR
    "src/Libraries/CommonCrypto/include"
    "src/Libraries/CommonCrypto/libcn/pd_cc_digest_bridge.c"
    "src/Libraries/libSystem/libc/stdlib/FreeBSD/reallocf.c"
    "src/Libraries/libSystem/libc/string/FreeBSD/strmode.c"
    "tools/iig-selfhost"
  ] ++ buildTools));
  coreFoundationSource = sourceWith "puredarwin-corefoundation-source" [
    "src/Frameworks/CoreFoundation"
    "src/Libraries/libSystem/libc/pd-compat-include"
  ];
  coreServicesSource = sourceWith "puredarwin-coreservices-source" [
    "src/Libraries/CoreServices"
    "src/Frameworks/CFNetwork"
  ];
  securitySource = linkSideSource "puredarwin-security-source"
    [
      "src/Libraries/Security"
      "src/Libraries/libDER"
      "src/Libraries/CommonCrypto"
    ]
    (libSystemSourcePaths ++ [
      "src/Libraries/XPC/libxpc/include"
      # debugging.h includes <asl.h>
      "src/Libraries/syslog/libsystem_asl.tproj/include"
      # SecCFWrappers.h includes <IOKit/IOReturn.h>
      "src/Kernel/xnu/iokit"
      # SecItem.c/SecTrust.c include <os/activity.h>
      "src/Libraries/libsystem_trace"
      # SecPolicyLeafCallbacks.c includes <dlfcn.h>
      "src/Libraries/dyld/upstream/include"
      # SecCFError.c includes <notify.h>
      "src/Libraries/XPC/notify"
      # CommonCrypto reaches <mach-o/dyld.h> -> <architecture/byte_order.h>
      "src/Libraries/architecture"
      # SecTask.c includes <IOKit/IOKitLib.h> and <bsm/libbsm.h>
      "src/Libraries/IOKit"
      "src/Libraries/libdarwin/pd-compat-include"
    ]);
  systemConfigurationSource = linkSideSource "puredarwin-systemconfiguration-source"
    [
      "src/Libraries/SystemConfiguration"
      # configd links bootp's IPConfiguration plugin
      "src/Libraries/bootp"
      # configd compiles the dnsinfo, nwi and libSystemConfiguration server sides
      "src/Libraries/libSystemConfiguration"
      "src/Libraries/CrashReporterClient"
    ]
    (libSystemSourcePaths ++ [
      # report_symptoms.c includes <SymptomReporter/SymptomReporter.h>
      "src/Libraries/SymptomReporter"
      # SCPreferences.h includes <Security/Security.h>, and
      # SCNetworkConfigurationPrivate.h <IOKit/IOKitLib.h>.
      "src/Libraries/Security"
      "src/Libraries/IOKit"
      # SCNetworkInterface.c reads 802.1X config keys, ip_plugin.c reads
      # PPP link states.
      "src/Libraries/eap8021x"
      "src/Libraries/ppp"
      # configd's session.c needs IOKit/IOReturn.h, SCNetworkInterface.c
      # and InterfaceNamer need the IONetworkingFamily headers.
      "src/Kernel/xnu/iokit"
      "src/Kernel/Extensions/Network/IONetworkingFamily/include"
      "src/Kernel/Extensions/Storage/IOStorageFamily/include"
      "src/Kernel/Extensions/Bus/IOSerialFamily/include"
      "src/Kernel/Extensions/USB/IOUSBFamily/include"
      "src/Libraries/dyld/upstream/include"
    ]);
  iokitCFSource = linkSideSource "puredarwin-iokitcf-source"
    [ "src/Libraries/IOKit" ]
    (libSystemSourcePaths ++ [
      "src/Kernel/xnu/iokit"
      # IOHIDKeys.h and friends, shared between IOHIDLib and the kext. The
      # include/ tree is symlinks into IOHIDFamily/, so both are needed.
      "src/Kernel/Extensions/Input/IOHIDFamily/include"
      "src/Kernel/Extensions/Input/IOHIDFamily/IOHIDFamily"
      "src/Kernel/Extensions/Input/IOHIDFamily/IOHIDSystem/IOKit"
    ]);
  symptomReporterSource = linkSideSource "puredarwin-symptomreporter-source"
    [ "src/Libraries/SymptomReporter" ]
    libSystemSourcePaths;
  protocolBufferSource = sourceWith "puredarwin-protocolbuffer-source" [
    "src/Libraries/ProtocolBuffer"
  ];
  wirelessDiagnosticsSource = sourceWith "puredarwin-wirelessdiagnostics-source" [
    "src/Libraries/WirelessDiagnostics"
  ];
  diskArbitrationSource = linkSideSource "puredarwin-diskarbitration-source"
    [
      "src/Libraries/DiskArbitration"
      "src/Libraries/CrashReporterClient"
    ]
    (libSystemSourcePaths ++ [
      # DAServer.defs imports <Security/Authorization.h>.
      "src/Libraries/Security"
      "src/Libraries/IOKit"
      # IOMedia/IOBSD plus the CD/DVD/BD media class-name constants.
      "src/Kernel/Extensions/Storage/IOStorageFamily/include"
      "src/Kernel/Extensions/Storage/IOCDStorageFamily/include"
      "src/Kernel/Extensions/Storage/IODVDStorageFamily/include"
      "src/Kernel/Extensions/Storage/IOBDStorageFamily/include"
      "src/Kernel/xnu/iokit"
      "src/Libraries/dyld/upstream/include"
      # diskarbitrationd
      "src/Libraries/XPC"
      "src/Libraries/CommonCrypto"
      "src/Libraries/libdarwin"
      "src/Libraries/architecture"
      "src/Libraries/libsystem_trace"
    ]);
  objcSource = sourceWith "puredarwin-objc-source" [
    "src/Libraries/objc4"
    "src/Libraries/libunwind"
    # the private headers objc4 includes (libobjc.nix collects them)
    "src/Libraries/dyld/upstream/include/objc-shared-cache.h"
    "src/Libraries/dyld/upstream/include/mach-o/dyld_priv.h"
    "src/Libraries/libSystem/libplatform/private/_simple.h"
    "src/Libraries/libSystem/libplatform/private/os/lock_private.h"
    "src/Libraries/libSystem/pthread/compat-include/os/base_private.h"
    "src/Libraries/libSystem/libc/include/crt_externs.h"
    "src/Libraries/libSystem/libc/os/linker_set.h"
    "src/Libraries/libSystem/libc/os/variant_private.h"
    "src/Libraries/libSystem/libsystem_kernel/os/tsd.h"
    "src/Libraries/libSystem/pthread/private"
    "src/Kernel/xnu/libkern/libkern/Block_private.h"
    "src/Kernel/xnu/osfmk/kern/restartable.h"
    "src/Kernel/xnu/osfmk/mach/shared_region.h"
    "src/Libraries/libSystem/libmalloc/compat-include/System"
    "src/Kernel/xnu/osfmk/i386/cpu_capabilities.h"
    "src/Kernel/xnu/osfmk/arm/cpu_capabilities.h"
    "src/Kernel/xnu/osfmk/riscv/cpu_capabilities.h"
    "src/Kernel/xnu/libkern/os/reason_private.h"
    "src/Kernel/xnu/bsd/sys/reason.h"
    "tools/dyld-cache-builder/include/CrashReporterClient.h"
  ];
  libcxxDylibSource = sourceWith "puredarwin-libcxx-dylib-source" [
    "src/Libraries/libcxxabi"
    "src/Libraries/libcxx"
    "src/Libraries/libunwind"
    "src/Libraries/llvm-libc"
  ];
  foundationSource = sourceWith "puredarwin-foundation-source" [
    "src/Frameworks/Foundation"
  ];

in {
  inherit
    kernelSource
    libSystemSource
    kextsSource
    xnuHeadersSource
    kextsOnlyFiles
    kextsOnlySource
    userlandSource
    userlandSourceFor
    cctoolsSource
    coreFoundationSource
    coreServicesSource
    securitySource
    systemConfigurationSource
    iokitCFSource
    diskArbitrationSource
    symptomReporterSource
    protocolBufferSource
    wirelessDiagnosticsSource
    objcSource
    libcxxDylibSource
    foundationSource
    ;
  # the upstream tarballs, fetched with a given system's fetchurl, the only part that depends on the system
  fetched = pkgs: let
    xfconfSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfconf/4.20/xfconf-4.20.0.tar.bz2";
      sha256 = "sha256-i8Q8YPFxaxPPNfyJnio26pxs3DR4qPBRIg7vD1NWfv0=";
    };
    libxfce4uiSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/libxfce4ui/4.20/libxfce4ui-4.20.2.tar.bz2";
      sha256 = "sha256-XT1nsSRKEM7g6JsEV2bAX+EDX3k48EEKxqPYIitd+Qc=";
    };
    xfwm4Src = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfwm4/4.20/xfwm4-4.20.0.tar.bz2";
      sha256 = "sha256-pYtj5JOXqg2NHc8GNr6TyLtZJnea71Fl4IUokBkNzwY=";
    };
    garconSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/garcon/4.20/garcon-4.20.0.tar.bz2";
      sha256 = "sha256-f7hRfBIwnKTd+LQsNLwMMV446gd7VEK/zEUJQV/q2o8=";
    };
    exoSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/exo/4.20/exo-4.20.0.tar.bz2";
      sha256 = "sha256-Qnf3mSRfHv3gHNkX/VOLprEs+RyfinP+IDX9VFbsB40=";
    };
    xfce4SessionSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfce4-session/4.20/xfce4-session-4.20.4.tar.bz2";
      sha256 = "sha256-gFw3M3jQgHVNad0vINuVzcBmyJpPAkpBQ1yg1mVxxAI=";
    };
    xfce4PanelSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfce4-panel/4.20/xfce4-panel-4.20.8.tar.bz2";
      sha256 = "sha256-1pyx83eVOusfub287xLCRr6mZYbj8oaPO3WODozj0/4=";
    };
    xfdesktopSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfdesktop/4.20/xfdesktop-4.20.2.tar.bz2";
      sha256 = "sha256-HZvXYBX7bprKBec82ZjHxm7U/IwQtibgj8LrfDnfP3s=";
    };
    # vte 0.70.6, not the 0.84 nixpkgs pins: 0.84 hard-requires simdutf,
    # fast_float and fmt (all unported C++ libraries), while 0.70 needs only
    # glib/gtk3/pango/cairo/pcre2/fribidi - everything already here - with
    # gnutls and icu behind get_option(). xfce4-terminal asks for vte >= 0.51.3,
    # so 0.70 is comfortably new enough.
    # asmjit: a real third-party JIT library, used to prove PureDarwin supports
    # code generation the way an unmodified upstream JIT expects.
    asmjitSrc = pkgs.asmjit.src;
    vteSrc = pkgs.fetchurl {
      url = "https://download.gnome.org/sources/vte/0.70/vte-0.70.6.tar.xz";
      sha256 = "sha256-6Q4gjdWrcPlnXmtTLr1cjYMJQ75A7svZ026YCXkIAVI=";
    };
    xfce4TerminalSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/apps/xfce4-terminal/1.2/xfce4-terminal-1.2.0.tar.xz";
      sha256 = "sha256-aHTHuXXMPcO9Y21X/+xyPedFggLe/mU3dZPTp+BzS5Q=";
    };
    xfce4SettingsSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfce4-settings/4.20/xfce4-settings-4.20.5.tar.bz2";
      sha256 = "sha256-pfvg5RHM4p1gMyCt5XWtQAG9Vw5g83dgIzI3ukeK/+g=";
    };
    thunarSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/thunar/4.20/thunar-4.20.9.tar.bz2";
      sha256 = "sha256-6wmGnOk7Eu0oVniWf1XyQ8gz8rry+xDJhErHZI2ScMs=";
    };
    xfce4AppfinderSrc = pkgs.fetchurl {
      url = "https://archive.xfce.org/src/xfce/xfce4-appfinder/4.20/xfce4-appfinder-4.20.0.tar.bz2";
      sha256 = "sha256-gsqC933IPihdtFQ4wv4x30RRSKqYb/6/L6q+5K+ecwQ=";
    };
  in {
    inherit
      xfconfSrc
      libxfce4uiSrc
      xfwm4Src
      garconSrc
      exoSrc
      xfce4SessionSrc
      xfce4PanelSrc
      xfdesktopSrc
      asmjitSrc
      vteSrc
      xfce4TerminalSrc
      xfce4SettingsSrc
      xfce4AppfinderSrc
      thunarSrc
      ;
  };
}
