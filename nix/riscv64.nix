# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# riscv64 kernel, kexts, boot kernel collection and userland for qemu virt
{ lib
, pkgs
, mkPureDarwinBuild
, kernelSource
, kextsSource
, riscv64CrossToolchain
, compilerRtRiscv64Kernel
, compilerRtRiscv64Build
, kcTools
, libSystemBuild
, icuCoreBuild
, libcxxabiDylibBuild
, libcxxDylibBuild
, libobjcBuild
, nativeLd
, foundationSource
, coreFoundationBuild
, iokitCFStaticBuild
, iokitBuild
, launchdBuild
, launchctlBuild
, userlandBuild
, libiconvBuild
, ncursesBuild
, zshBuild
, mkSystemConfigurationBuild
, securitySource
, symptomReporterBuild
  # the riscv64 linux-Image loader, only in the local xnu-loader checkout for now
, xnuLoaderRiscv64 ? null
}:

let
  # cmake target names, in kc-builder load order (dependencies first)
  kextTargets = [
    "corecrypto.kext" "pthread.kext" "amfi.kext" "Sandbox.kext" "PDRiscvPlatformExpert"
    # virtio sits behind pci, PDEcamPCI is the device tree driven host bridge
    "IOPCIFamily" "PDEcamPCI"
    "IOStorageFamily" "IOCDStorageFamily.kext" "IODVDStorageFamily.kext"
    "IOBDStorageFamily.kext"
    "ext4.kext" "AppleFileSystemDriver.kext" "Ext4FileSystemDriver.kext"
    "msdosfs.kext" "apfs.kext" "ApfsFileSystemDriver.kext"
    "hfs.kext" "HFSEncodings.kext"
    "IOHIDFamily.kext"
    "IOUSBFamily" "IOUSBCompositeDriver.kext" "AppleUSBMergeNub.kext"
    "IOUSBHIDDriver.kext"
    "IOGraphicsFamily.kext"
    "IOVirtIOFamily.kext" "IOVirtIOGPU.kext"
    "IONetworkingFamily.kext"
    "IOVirtIOBlock.kext" "IOVirtIONet.kext"
    "PDWatchdog.kext" "PDIOSurface.kext"
  ];
  kextBundle = t: if lib.hasSuffix ".kext" t then t else "${t}.kext";
  kextNames = map kextBundle kextTargets;

  kernelRiscv64VirtDebugBuild = mkPureDarwinBuild {
    pname = "puredarwin-kernel-riscv64-virt-debug";
    src = kernelSource;
    buildTargets = [ "xnu" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = true;
    xnuKernelConfig = "DEBUG";
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
    # soft-float kernel, the double and float helpers come from compiler-rt
    extraCmakeFlags = [
      "-DPUREDARWIN_KERNEL_COMPILER_RT=${compilerRtRiscv64Kernel}/lib/libcompiler_rt.a"
    ];
  };

  # kexts only need the installed kernel headers
  kextsRiscv64Build = mkPureDarwinBuild {
    pname = "puredarwin-kexts-riscv64";
    src = kextsSource;
    buildTargets = kextTargets;
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = kextNames;
    enableIOGraphicsFamily = true;
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
  };

  # userland starts at libSystem, the same cmake targets as arm64
  libSystemRiscv64Build = libSystemBuild.override {
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
    compilerRtRiscv64 = compilerRtRiscv64Build;
  };

  # userland runtime dylibs, the arm64 recipes built by the riscv64 toolchain
  riscv64Userland = {
    darwinCrossToolchain = riscv64CrossToolchain;
    targetTriple = "riscv64-apple-darwin20.4";
    libSystem = libSystemRiscv64Build;
  };
  libcxxabiDylibRiscv64Build = libcxxabiDylibBuild.override riscv64Userland;
  libcxxDylibRiscv64Build = libcxxDylibBuild.override (riscv64Userland // {
    libcxxabiDylib = libcxxabiDylibRiscv64Build;
  });
  icuCoreRiscv64Build = icuCoreBuild.override (riscv64Userland // {
    libcxxabiDylib = libcxxabiDylibRiscv64Build;
    libcxxDylib = libcxxDylibRiscv64Build;
  });
  libobjcRiscv64Build = libobjcBuild.override (riscv64Userland // {
    libcxxabiDylib = libcxxabiDylibRiscv64Build;
    libcxxDylib = libcxxDylibRiscv64Build;
  });

  # base system: the arm64 minimal set (nix/arm64.nix) built by the riscv64 toolchain
  mkRiscv64Build = file: deps:
    let f = import file;
    in pkgs.callPackage f (builtins.intersectAttrs (builtins.functionArgs f)
      (riscv64Userland // {
        inherit nativeLd;
        # c++ recipes that link with -nostdlib take the runtime explicitly
        libcxxDylib = libcxxDylibRiscv64Build;
        libcxxabiDylib = libcxxabiDylibRiscv64Build;
      }) // deps);

  coreFoundationRiscv64Build = coreFoundationBuild.override (riscv64Userland // {
    icu = icuCoreRiscv64Build;
    libobjc = libobjcRiscv64Build;
  });
  libffiRiscv64Build = mkRiscv64Build ./pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libffi";
    version = pkgs.libffiReal.version;
    src = pkgs.libffiReal.src;
    # the riscv assembly is elf only, mach-o symbol names and sys_icache_invalidate for darwin
    patches = [ ./pkgs/base/libffi-riscv64-darwin.patch ];
    configureFlags = [
      "--disable-docs"
      "--disable-multi-os-directory"
    ];
  };
  libxml2Riscv64Build = mkRiscv64Build ./pkgs/base/libxml2.nix {
    inherit (pkgs) libxml2 meson ninja python3 git;
  };
  foundationRiscv64Build = mkRiscv64Build ./pkgs/apple/foundation.nix {
    libobjc = libobjcRiscv64Build;
    corefoundation = coreFoundationRiscv64Build;
    icu = icuCoreRiscv64Build;
    libffi = libffiRiscv64Build;
    libxml2 = libxml2Riscv64Build;
    dnssdInclude = ../src/Libraries/mDNSResponder/mDNSShared;
    notifyInclude = ../src/Libraries/XPC/notify;
    src = "${foundationSource}/src/Frameworks/Foundation";
  };
  # IOKit links IOKitCF statically, so it needs one built for riscv64 too
  iokitCFStaticRiscv64Build = iokitCFStaticBuild.override {
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
  };
  iokitRiscv64Build = iokitBuild.override (riscv64Userland // {
    corefoundation = coreFoundationRiscv64Build;
    iokitCFStatic = iokitCFStaticRiscv64Build;
    libobjc = libobjcRiscv64Build;
    foundation = foundationRiscv64Build;
  });
  launchdRiscv64Build = launchdBuild.override (riscv64Userland // {
    corefoundation = coreFoundationRiscv64Build;
    iokit = iokitRiscv64Build;
  });
  launchctlRiscv64Build = launchctlBuild.override (riscv64Userland // {
    corefoundation = coreFoundationRiscv64Build;
    iokit = iokitRiscv64Build;
  });
  # the userlandBuild cli targets without the xorg ddx drivers
  userlandRiscv64Build = (userlandBuild.override {
    pname = "puredarwin-userland-riscv64";
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
    prebuiltLibSystem = libSystemRiscv64Build;
    xorgDriverIncludes = null;
    buildTargets = (import ./lib/userland-targets.nix).cli;
  }).overrideAttrs (old: {
    # ldid has no riscv64 cpu type and aborts, that kernel does not check signatures
    postInstall = builtins.replaceStrings [ "ldid -S" ] [ ": ldid -S" ] (old.postInstall or "");
  });

  # the shell and toolbox the arm64 minimal image carries
  libiconvRiscv64Build = libiconvBuild.override riscv64Userland;
  ncursesRiscv64Build = ncursesBuild.override riscv64Userland;
  zshRiscv64Build = zshBuild.override (riscv64Userland // {
    ncurses = ncursesRiscv64Build;
    libiconv = libiconvRiscv64Build;
  });
  zlibRiscv64Build = mkRiscv64Build ./pkgs/x11/xvfb-zlib.nix { inherit (pkgs) zlib; };
  toyboxRiscv64Build = mkRiscv64Build ./pkgs/base/toybox.nix { zlib = zlibRiscv64Build; };
  nprocRiscv64Build = mkRiscv64Build ./pkgs/base/nproc.nix { appleSdk = pkgs.appleSdk; };
  # no gl or x11 stack on riscv64 yet, the same report arm64 boards without gl get
  fastfetchRiscv64Build = mkRiscv64Build ./pkgs/apps/fastfetch.nix {
    fastfetch = pkgs.fastfetch;
    corefoundation = coreFoundationRiscv64Build;
    foundation = foundationRiscv64Build;
    libobjc = libobjcRiscv64Build;
    iokit = iokitRiscv64Build;
    openglFramework = null;
    mesa = null;
    glu = null;
    withOpenGL = false;
    withX11 = false;
  };

  # configd and its IPConfiguration plugin name en0 and run dhcp on it, the arm64 configd set
  libzDylibRiscv64Build = mkRiscv64Build ./pkgs/base/libz-dylib.nix { inherit (pkgs) zlib; };
  opensslThreadsRiscv64Build = mkRiscv64Build ./pkgs/base/openssl.nix {
    inherit (pkgs) openssl perl;
    withThreads = true;
  };
  sqliteRiscv64Build = mkRiscv64Build ./pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-sqlite";
    inherit (pkgs.sqlite) version;
    # nixpkgs' sqlite src is a .zip the default unpacker cannot read
    src = pkgs.runCommand "sqlite-src-${pkgs.sqlite.version}" { nativeBuildInputs = [ pkgs.unzip ]; } ''
      unzip -q ${pkgs.sqlite.src}
      mkdir -p $out
      cp -R sqlite-src-*/. $out/
      chmod -R u+w $out
    '';
    configureFlags = [ "--disable-readline" "--disable-editline" ];
  };
  securityRiscv64Build = mkRiscv64Build ./pkgs/apple/security.nix {
    pname = "puredarwin-security-riscv64";
    puredarwinArch = "riscv64";
    inherit mkPureDarwinBuild riscv64CrossToolchain;
    corefoundation = coreFoundationRiscv64Build;
    libobjc = libobjcRiscv64Build;
    foundation = foundationRiscv64Build;
    sqlite = sqliteRiscv64Build;
    src = securitySource;
    openssl = opensslThreadsRiscv64Build;
    libz = libzDylibRiscv64Build;
    perl = pkgs.perl;
  };
  symptomReporterRiscv64Build = symptomReporterBuild.override {
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
    prebuiltLibSystem = libSystemRiscv64Build;
  };
  systemConfigurationRiscv64Build = (mkSystemConfigurationBuild {
    corefoundation = coreFoundationRiscv64Build;
    libobjc = libobjcRiscv64Build;
    security = securityRiscv64Build;
    iokit = iokitRiscv64Build;
    symptomReporter = symptomReporterRiscv64Build;
    libSystem = libSystemRiscv64Build;
  }).override {
    puredarwinArch = "riscv64";
    inherit riscv64CrossToolchain;
  };

  # same composition order as splitBaseSystemArm64VirtMinimal
  splitBaseSystemRiscv64VirtMinimal = pkgs.runCommand "puredarwin-basesystem-riscv64-virt-minimal-0.1" { } ''
    mkdir -p "$out"
    cp -a ${libSystemRiscv64Build}/. "$out/"
    chmod -R u+w "$out"
    # launchd links CoreFoundation and IOKit, which pull in the rest of the runtime
    for p in ${icuCoreRiscv64Build} ${libcxxabiDylibRiscv64Build} ${libcxxDylibRiscv64Build} \
      ${libobjcRiscv64Build} ${coreFoundationRiscv64Build} ${foundationRiscv64Build} \
      ${iokitRiscv64Build} ${launchdRiscv64Build} ${launchctlRiscv64Build} \
      ${securityRiscv64Build} ${symptomReporterRiscv64Build} ${systemConfigurationRiscv64Build}; do
      cp -a "$p"/. "$out/"
      chmod -R u+w "$out"
    done
    if [ -e "$out/pd-sbin/launchd" ]; then
      mkdir -p "$out/sbin"
      cp "$out/pd-sbin/launchd" "$out/sbin/launchd"
      rm -rf "$out/pd-sbin"
    fi
    for p in ${userlandRiscv64Build} ${kernelRiscv64VirtDebugBuild} ${kextsRiscv64Build}; do
      cp -a "$p"/. "$out/"
      chmod -R u+w "$out"
    done
  '';

  # the loader cannot scan the disk, so the root partition carries a fixed uuid that boot-args
  # names, upper case since IOMedia publishes it the way xnu's uuid_unparse spells it
  riscv64VirtRootUUID = "6F1C2B8E-4D3A-4E5F-9A7B-1C2D3E4F5A6B";
  riscv64VirtBootArgs = "-v debug=0x14e serial=3 keepsyms=1 wdt=-1 boot-uuid=${riscv64VirtRootUUID}";

  imageRiscv64VirtMinimalBuild = pkgs.callPackage ../image.nix {
    baseSystem = splitBaseSystemRiscv64VirtMinimal;
    extraPackages = [ zshRiscv64Build libiconvRiscv64Build toyboxRiscv64Build nprocRiscv64Build fastfetchRiscv64Build ];
    kc = kcRiscv64VirtDebugBuild;
    xnuLoader = null;
    apfsprogs = pkgs.apfsprogs;
    espMB = 64;
    rootMB = 512;
    rootUUID = riscv64VirtRootUUID;
    imageFileName = "puredarwin-riscv64-virt-minimal.img";
    bootArgs = riscv64VirtBootArgs;
  };

  # the loader reads EFI/BOOT/kernel and EFI/BOOT/boot-args.txt from its initrd
  initrdRiscv64VirtBuild = pkgs.runCommand "puredarwin-initrd-riscv64-virt-0.1" {
    nativeBuildInputs = [ pkgs.cpio ];
  } ''
    mkdir -p root/EFI/BOOT "$out"
    cp ${kcRiscv64VirtDebugBuild}/kernel root/EFI/BOOT/kernel
    printf '%s' ${lib.escapeShellArg riscv64VirtBootArgs} > root/EFI/BOOT/boot-args.txt
    (cd root && find EFI | sort | cpio -o -H newc --reproducible --quiet) > "$out/initrd.cpio"
  '';

  # boots the minimal image on qemu virt, the disk is a writable copy in the state dir
  runRiscv64Virt = pkgs.writeShellApplication {
    name = "puredarwin-riscv64-virt";
    runtimeInputs = [ pkgs.qemu pkgs.coreutils pkgs.cpio pkgs.findutils ];
    text = ''
      state_dir="''${PUREDARWIN_RISCV64_VM_STATE_DIR:-$PWD/.puredarwin-riscv64-virt}"
      image="''${PUREDARWIN_IMAGE:-$state_dir/puredarwin-riscv64-virt-minimal.img}"
      loader="''${PUREDARWIN_LOADER:-${if xnuLoaderRiscv64 == null
        then throw "riscv64 runner: build with --override-input xnu-loader path:$HOME/development/darwin/xnu-loader"
        else "${xnuLoaderRiscv64}/boot/xnu-loader.Image"}}"
      initrd="''${PUREDARWIN_INITRD:-${initrdRiscv64VirtBuild}/initrd.cpio}"

      mkdir -p "$state_dir"
      if [ "''${PUREDARWIN_RISCV64_RESET_DISK:-0}" = 1 ] || [ ! -e "$image" ]; then
        rm -f "$image"
        cp --sparse=always ${imageRiscv64VirtMinimalBuild}/puredarwin-riscv64-virt-minimal.img "$image"
        chmod u+w "$image"
      fi

      # PUREDARWIN_RISCV64_GPU=1 adds a virtio-gpu and a display (PUREDARWIN_VM_DISPLAY, gtk by default),
      # the serial console stays on this terminal
      display_args=(-nographic)
      if [ "''${PUREDARWIN_RISCV64_GPU:-0}" = 1 ]; then
        display_args=(-device virtio-gpu-pci -serial mon:stdio -display "''${PUREDARWIN_VM_DISPLAY:-gtk}")
        # the console follows the virtio-gpu framebuffer only with gopconsole=1, so the
        # stock initrd is copied with that arg added, unless PUREDARWIN_INITRD was given
        if [ -z "''${PUREDARWIN_INITRD:-}" ]; then
          gpu_root="$state_dir/initrd-gpu"
          rm -rf "$gpu_root"
          mkdir -p "$gpu_root"
          (cd "$gpu_root" && cpio -id --quiet < "$initrd" && chmod -R u+w EFI \
            && printf '%s gopconsole=1' "$(cat EFI/BOOT/boot-args.txt)" > EFI/BOOT/boot-args.txt \
            && find EFI | sort | cpio -o -H newc --quiet > "$state_dir/initrd-gpu.cpio")
          rm -rf "$gpu_root"
          initrd="$state_dir/initrd-gpu.cpio"
        fi
      fi

      exec qemu-system-riscv64 \
        -M virt \
        -smp "''${PUREDARWIN_VM_SMP:-2}" \
        -m "''${PUREDARWIN_VM_MEMORY:-2G}" \
        "''${display_args[@]}" \
        -bios default \
        -kernel "$loader" \
        -initrd "$initrd" \
        -drive if=none,id=system,file="$image",format=raw \
        -device virtio-blk-pci,drive=system \
        -device virtio-net-pci,netdev=net0 \
        -netdev user,id=net0 \
        -no-reboot \
        "$@"
    '';
  };

  kcRiscv64VirtDebugBuild = pkgs.callPackage ./pkgs/toolchain/kc-riscv64.nix {
    kernel = kernelRiscv64VirtDebugBuild;
    inherit kernelSource kcTools kextNames;
    kexts = kextsRiscv64Build;
  };
in
{
  inherit
    kextNames
    kernelRiscv64VirtDebugBuild
    kextsRiscv64Build
    kcRiscv64VirtDebugBuild
    libSystemRiscv64Build
    icuCoreRiscv64Build
    libcxxabiDylibRiscv64Build
    libcxxDylibRiscv64Build
    libobjcRiscv64Build
    coreFoundationRiscv64Build
    libffiRiscv64Build
    libxml2Riscv64Build
    foundationRiscv64Build
    iokitRiscv64Build
    launchdRiscv64Build
    launchctlRiscv64Build
    userlandRiscv64Build
    libiconvRiscv64Build
    ncursesRiscv64Build
    zshRiscv64Build
    toyboxRiscv64Build
    nprocRiscv64Build
    fastfetchRiscv64Build
    libzDylibRiscv64Build
    opensslThreadsRiscv64Build
    sqliteRiscv64Build
    securityRiscv64Build
    symptomReporterRiscv64Build
    systemConfigurationRiscv64Build
    splitBaseSystemRiscv64VirtMinimal
    imageRiscv64VirtMinimalBuild
    initrdRiscv64VirtBuild
    runRiscv64Virt
    ;
}
