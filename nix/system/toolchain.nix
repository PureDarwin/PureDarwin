# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# toolchain.nix - the package set with the SDK, the source trees and the cross toolchains every other part builds with.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) arm64 compilerRtArm64Build compilerRtBuild corecryptoSrc iig-tools lib nativeMesonToolsDir nixpkgs pd
    riscv64 self sourceTrees system;
  # Two stages so the MIG-generated <mach/*.h> can be produced at build
  # time instead of being carried pre-generated: the base SDK has the
  # hand-written headers migcom itself needs, and the final SDK adds
  # what migcom emits from xnu's .defs.
  # pdSourceRevision: the commit an image's install manifest names (image.nix)
  # One package set with the SDK laid over it. It used to be nixpkgs plus .extend, a second fixpoint that
  # evaluated stdenv and every nixpkgs package the SDK needs twice. The SDK is built from this set itself,
  # without the overlay's own names, as it was from the plain set, and the sets derived from it (pkgsCross
  # and the like) get that same native SDK through the overlay, as they did with .extend.
  sdkCallPackage = lib.callPackageWith (builtins.removeAttrs pkgs [ "appleSdk" "pdSourceRevision" ]);
  appleSdkBase = sdkCallPackage ../pkgs/toolchain/apple-sdk-pinned.nix { };
  sdkMigcom = sdkCallPackage ../pkgs/toolchain/migcom.nix {
    appleSdk = appleSdkBase;
  };
  sdk = sdkCallPackage ../pkgs/toolchain/apple-sdk-pinned.nix {
    migcom = sdkMigcom;
  };
  sdkOverlay = _: _: {
    appleSdk = sdk;
    pdSourceRevision = self.shortRev or self.dirtyShortRev or "unknown";
  };
  pkgs = import nixpkgs { inherit system; overlays = [ sdkOverlay ]; };
  inherit (pkgs) appleSdk;
  appleSdkXcode = pkgs.callPackage ../pkgs/toolchain/apple-sdk-xcode.nix { inherit appleSdk; };
  isDarwin = pkgs.stdenv.hostPlatform.isDarwin;
  # Component source trees (see nix/sources.nix), the tarballs fetched with this system's fetchurl.
  sources = sourceTrees // sourceTrees.fetched pkgs;
  inherit (sources)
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
  iig = iig-tools.packages.${system}.default or (
    (pkgs.callPackage iig-tools { }).overrideAttrs (old: {
      meta = (old.meta or { }) // {
        platforms = pkgs.lib.platforms.unix;
      };
    })
  );
  # Bootstrap toolchain: ld64.lld, used only to build the real cctools
  # ld64 below. Everything else uses darwinCrossToolchain, which has the
  # real linker - lld silently ignores -dylib_file/-image_base/-segaddr.
  bootstrapCrossToolchain =
    pkgs.callPackage ../pkgs/toolchain/toolchain.nix { };
  libtapi = pkgs.callPackage ../pkgs/toolchain/libtapi.nix { };
  # Every host uses the in-tree cctools ld64, so the Mach-O the kexts
  # and kernel get is the same everywhere; it is also what lets a Mac
  # link kexts as MH_BUNDLE (see cmake/kext.cmake), which is the layout
  # kc-builder expects.
  llvmRiscvMachO = pkgs.callPackage ../pkgs/toolchain/llvm-riscv-macho { };
  nativeLd =
    pkgs.callPackage ../pkgs/toolchain/native-ld.nix {
      darwinCrossToolchain = bootstrapCrossToolchain;
      inherit libtapi iig;
      inherit corecryptoSrc;
    };
  # ctfconvert, ctfmerge and ctf_insert for the build host, the kernel's CTF for dtrace
  dtraceCtfHost = pkgs.callPackage ../pkgs/toolchain/dtrace-ctf-host.nix { inherit nativeLd; };
  # dyld-1335's shared cache builder for the build host
  pdCacheBuilder = pkgs.callPackage ../pkgs/toolchain/pd-cache-builder.nix { llvmPackages = pkgs.llvmPackages_19; };
  # Not actually a *cross* toolchain on Darwin - the wrappers pin the
  # target triple, the pinned SDK and the linker, which is what every
  # consumer wants on either host. toolchain.nix is built from nixpkgs'
  # llvmPackages_21, which exists on both.
  darwinCrossToolchain = pkgs.callPackage ../pkgs/toolchain/toolchain.nix {
    inherit nativeLd;
  };
  arm64CrossToolchain = pkgs.callPackage ../pkgs/toolchain/toolchain.nix {
    inherit nativeLd;
    target = "arm64-apple-darwin20.4";
    clangTarget = "arm64-apple-macosx26.5";
  };
  # riscv64 mach-o through the patched llvm and the in-tree ld64
  riscv64CrossToolchain = pkgs.callPackage ../pkgs/toolchain/toolchain.nix {
    inherit nativeLd;
    llvmPackages_21 = llvmRiscvMachO;
    target = "riscv64-apple-darwin20.4";
    clangTarget = "riscv64-apple-macosx26.5";
  };
  # userland builtins, hard float rv64gc/lp64d like everything outside the kernel
  compilerRtRiscv64Build = pkgs.callPackage ../pkgs/toolchain/compiler-rt.nix {
    darwinCrossToolchain = riscv64CrossToolchain;
    nativeMesonTools = nativeMesonToolsDir;
    inherit nativeLd;
    llvmSrc = pkgs.llvmPackages_21.libllvm.monorepoSrc;
    llvmVersion = pkgs.llvmPackages_21.llvm.version;
    targetTriple = "riscv64-apple-darwin20.4";
    targetArch = "riscv64";
  };
  compilerRtRiscv64Kernel = pkgs.callPackage ../pkgs/toolchain/compiler-rt-riscv64-kernel.nix {
    inherit riscv64CrossToolchain;
    llvmSrc = pkgs.llvmPackages_21.libllvm.monorepoSrc;
    llvmVersion = pkgs.llvmPackages_21.llvm.version;
  };
  # The Pi Zero's ARM1176 is ARMv6; there is no macosx deployment
  # target for 32-bit ARM, so the triple stays a plain darwin one.
  armv6CrossToolchain = pkgs.callPackage ../pkgs/toolchain/toolchain.nix {
    inherit nativeLd;
    target = "armv6-apple-darwin20.4";
    clangTarget = "armv6-apple-darwin20.4";
  };
  nativeUnifdef = pkgs.callPackage ../pkgs/toolchain/unifdef.nix { };
  nativeMigcom = pkgs.callPackage ../pkgs/toolchain/migcom.nix { };
  libapfsrwBuild = pd.x86_64.libapfsrw;

  mkPureDarwinBuild = args: pkgs.callPackage ../../build.nix ({
    inherit appleSdk darwinCrossToolchain nativeLd nativeUnifdef nativeMigcom iig;
    inherit corecryptoSrc;
    compilerRt = compilerRtBuild;
    compilerRtArm64 = arm64.compilerRtArm64Build or null;
    compilerRtRiscv64 = compilerRtRiscv64Build;
  } // args);

in
{ inherit appleSdk appleSdkBase appleSdkXcode arm64CrossToolchain armv6CrossToolchain asmjitSrc
    bootstrapCrossToolchain cctoolsSource compilerRtRiscv64Build compilerRtRiscv64Kernel coreFoundationSource
    coreServicesSource darwinCrossToolchain diskArbitrationSource dtraceCtfHost exoSrc foundationSource garconSrc iig
    iokitCFSource isDarwin kernelSource kextsOnlyFiles kextsOnlySource kextsSource libSystemSource libapfsrwBuild
    libcxxDylibSource libtapi libxfce4uiSrc llvmRiscvMachO mkPureDarwinBuild nativeLd nativeMigcom nativeUnifdef
    objcSource pdCacheBuilder pkgs protocolBufferSource riscv64CrossToolchain sdk sdkCallPackage sdkMigcom sdkOverlay
    securitySource sources symptomReporterSource systemConfigurationSource thunarSrc userlandSource userlandSourceFor vteSrc
    wirelessDiagnosticsSource xfce4AppfinderSrc xfce4PanelSrc xfce4SessionSrc xfce4SettingsSrc xfce4TerminalSrc
    xfconfSrc xfdesktopSrc xfwm4Src xnuHeadersSource; }
