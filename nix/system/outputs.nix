# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# outputs.nix - what one system gives the flake: packages, legacyPackages, tests, apps and dev shells
s:
let
  inherit (s) appleSdk appleSdkXcode arm64 arm64Packages cgScreenDemoBuild commonPackages darwinCrossToolchain devShell drmAmdgpuBuild
    drmI915Build drmKmodI915Src drmKmodNouveauSrc drmKmodRadeonSrc drmKmodSrc drmMsmArm64Build drmNouveauArm64Build
    drmNouveauBuild drmNvidiaBuild drmPanfrostArm64Build drmRadeonBuild drmVirtioBuild dtbSc8280xpX13s
    dtbTegra210P2371_2180 i915Firmware imageExtraPackagesArm64Configd imageGpuBuild imageNvidiaBuild
    imageVirtioDrmBuild isDarwin kcGpuBuild kcNvidiaBuild kextBuilds lib libdrmAmdgpuBuild libelfBuild linuxApps
    linuxPackages mesaAmdgpuBuild mesaGpuBuild mesaVenusDrmBuild mkAmdgpuFirmware mkSecureBootImage
    mkSecureBootImageUnsigned nativeLd nixPortPackages nouveauFirmware nouveauFirmwareGm20b nvUvmBuild nvidia580 pd
    pdnvprobeBuild pdnvvkBuild pdpolyglotA64Packages pdresBuild pkgs probePackages radeonFirmware self system testImageNames xnu-loader;
  nativeStdenv = pkgs.callPackage ../stdenv {
    inherit appleSdkXcode darwinCrossToolchain nativeLd;
    nixpkgs = self.inputs.nixpkgs-darwin-x86;
    localSystem = system;
  };
in
rec {
  # everything the flake builds, sorted into the outputs by nix/outputs.nix
  all = allBase
    # the msm8916 uz801 stick: boot images, its open firmware chain and the lk2nd runner
    // lib.optionalAttrs (!isDarwin) (import ../msm8916-uz801.nix {
      inherit pkgs lib system xnu-loader;
      p = allBase;
      configdPackages = imageExtraPackagesArm64Configd;
    });
  allBase = {
    iovirtiogpu-kext = kextBuilds.IOVirtIOGPU;
    # the MacroSilicon MS9133 usb display, in the desktop images' aux KC only
    kexts-ms9133 = kextBuilds.PDMS9133;
    # the aquantia 10g nics alone, also in the desktop images' aux KC
    kexts-aquantia = kextBuilds.PDFBSDaq;
    apple-sdk = appleSdk;
    apple-sdk-xcode = appleSdkXcode;
    cg-screen-demo = cgScreenDemoBuild;
    pdres = pdresBuild;
    drm-kmod-src = drmKmodSrc;
    drm-amdgpu = drmAmdgpuBuild;
    drm-msm-arm64 = drmMsmArm64Build;
    drm-panfrost-arm64 = drmPanfrostArm64Build;
    drm-nouveau-arm64 = drmNouveauArm64Build;
    nouveau-firmware-gm20b = nouveauFirmwareGm20b;
    dtb-tegra210-p2371-2180 = dtbTegra210P2371_2180;
    dtb-sc8280xp-x13s = dtbSc8280xpX13s;
    libdrm-amdgpu = libdrmAmdgpuBuild;
    libelf = libelfBuild;
    mesa-amdgpu = mesaAmdgpuBuild;
    mesa-gpu = mesaGpuBuild;
    drm-kmod-radeon-src = drmKmodRadeonSrc;
    drm-radeon = drmRadeonBuild;
    drm-virtio = drmVirtioBuild;
    mesa-venus-drm = mesaVenusDrmBuild;
    radeon-firmware = radeonFirmware;
    drm-kmod-i915-src = drmKmodI915Src;
    drm-i915 = drmI915Build;
    drm-kmod-nouveau-src = drmKmodNouveauSrc;
    drm-nouveau = drmNouveauBuild;
    drm-nvidia = drmNvidiaBuild;
    nvidia-uvm = nvUvmBuild;
    nouveau-firmware = nouveauFirmware;
    i915-firmware = i915Firmware;
    kc-gpu = kcGpuBuild;
    pdnvprobe = pdnvprobeBuild;
    nvidia-580 = nvidia580;
    pdnvvk = pdnvvkBuild;
    kc-nvidia = kcNvidiaBuild;
    amdgpu-firmware-default = mkAmdgpuFirmware [ "granite-ridge" "mendocino" "navi10" "navi12" "navi14" "navi21" "navi22" "navi23" "navi24" "renoir" "rembrandt" ];
    amdgpu-firmware-all = mkAmdgpuFirmware "all";
  } // commonPackages // arm64Packages // probePackages // pdpolyglotA64Packages // removeAttrs linuxPackages (lib.attrValues testImageNames) // {
    # the one x86 image: every gpu and wifi driver, BIOS, 64-bit and 32-bit UEFI on the same disk
    image = imageGpuBuild;
    image-sb = mkSecureBootImage imageGpuBuild;
  } // lib.optionalAttrs (builtins.pathExists ../secureboot/PUREDARWIN.cer) {
    # the release Secure Boot image with its loaders unsigned, for tag-release.sh sign-sb and the hardware key
    image-sb-unsigned = mkSecureBootImageUnsigned imageGpuBuild;
  } // {
    image-virtio-drm = imageVirtioDrmBuild;
    # the same plus the Onyx2D GLES test programs (o2test, calayer-golden) under /usr/local/libexec/o2tests, for benchmarks in a VM
    image-virtio-drm-o2tests = imageVirtioDrmBuild.override (old: { extraPackages = old.extraPackages ++ [ pd.x86_64.o2gles-tests ]; });
    # NVIDIA 580 defaults to Maxwell through Volta. pdnv_gsp=1 also permits Turing through Ada.
    image-nvidia = imageNvidiaBuild;
  }
    // lib.filterAttrs (_: lib.isDerivation) nixPortPackages
    # nixpkgs' darwin stdenv for PureDarwin itself (nix/stdenv), from the last nixpkgs with x86_64-darwin
    // lib.optionalAttrs (system == "x86_64-linux") {
      stdenv-kit = nativeStdenv.kit;
      stdenv-bootstrap-tools = nativeStdenv.tools;
      stdenv-sdk = nativeStdenv.sdkSrc;
    }
    # the frameworks built for the browser with emscripten (see nix/wasm.nix)
    // import ../wasm.nix { inherit pkgs lib; };
  # every package by target and scope name: nix build .#pd.x86_64.zsh, .#pd.arm64.zsh
  outputs = import ../outputs.nix {
    inherit lib all tests;
    pd = pd.x86_64;
    pdArm64 = arm64.pdArm64 or { };
  };
  inherit (outputs) packages legacyPackages;
  # the package set itself, so hydraJobs uses the same instance
  inherit pkgs;
  # images that boot to run one test, apart from the shipped ones: nix build .#tests.cg
  tests = lib.optionalAttrs (!isDarwin) (lib.mapAttrs (_: n: linuxPackages.${n}) testImageNames);
  apps = lib.optionalAttrs (!isDarwin) (linuxApps // {
    # metal shaders in a Linux window (pdmtl demo): nix run .#metal-window
    metal-window = {
      type = "app";
      program = "${arm64Packages.metal-window}/bin/metal-window";
    };
    # the riscv64 qemu virt image on the serial console: nix run .#riscv64-virt
    riscv64-virt = {
      type = "app";
      program = "${probePackages.riscv64-virt-runner}/bin/puredarwin-riscv64-virt";
    };
  });
  devShells = {
    kernel = devShell;
    default = devShell;
  };
}
