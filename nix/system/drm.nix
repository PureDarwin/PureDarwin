# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# drm.nix - the drm-kmod trees, the drm kexts and the GPU firmware.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) arm64 arm64CrossToolchain drmKextPostPatch drmKextSource drmKextSourceWith kextsOnlyArgs kextsSource lib
    mkPureDarwinBuild pd pkgs xnuHeadersArm64Build xnuHeadersBuild;
  # FreeBSD's drm-kmod (Linux 6.14 DRM and amdgpu on LinuxKPI), with the
  # files PureDarwin leaves out removed and its small patch applied
  drmKmodSrc = pkgs.runCommand "puredarwin-drm-kmod-src" {
    src = pkgs.fetchFromGitHub {
      owner = "freebsd";
      repo = "drm-kmod";
      rev = "c16de0f9fa84f70b9551f69fde837a7f3a73c0e9";
      sha256 = "00rbflry435i0h54pgca5fzp0qsvbgzcxzv0c832znksr174k6pa";
    };
  } ''
    cp -r $src $out
    chmod -R u+w $out
    cd $out
    rm -rf drivers/gpu/drm/i915 drivers/gpu/drm/radeon
    grep -v '^#' ${../../src/Kernel/fbsdkpi/drm/drm-kmod-remove.txt} | while read -r f; do
      rm -rf "$f"
    done
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-pd.patch}
  '';
  # the same drm-kmod with i915 kept, its PureDarwin patch applied and the
  # unlicensed or GPL i915 files PD replaces left out
  drmKmodI915Src = pkgs.runCommand "puredarwin-drm-kmod-i915-src" {
    src = drmKmodSrc.src;
  } ''
    cp -r $src $out
    chmod -R u+w $out
    cd $out
    rm -rf drivers/gpu/drm/radeon
    grep -v '^#' ${../../src/Kernel/fbsdkpi/drm/drm-kmod-remove.txt} | while read -r f; do
      rm -rf "$f"
    done
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-pd.patch}
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-i915-pd.patch}
  '';
  # the same drm-kmod with radeon kept and its PureDarwin patch applied. radeon_freebsd.c
  # and the trace and register table headers carry no licence notice, PD brings its own
  # trace header and regenerates the tables from reg_srcs with the MIT mkregtable
  drmKmodRadeonSrc = pkgs.runCommand "puredarwin-drm-kmod-radeon-src" {
    src = drmKmodSrc.src;
    nativeBuildInputs = [ pkgs.stdenv.cc ];
  } ''
    cp -r $src $out
    chmod -R u+w $out
    cd $out
    rm -rf drivers/gpu/drm/i915
    grep -v '^#' ${../../src/Kernel/fbsdkpi/drm/drm-kmod-remove.txt} | while read -r f; do
      rm -rf "$f"
    done
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-pd.patch}
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-radeon-pd.patch}
    r=drivers/gpu/drm/radeon
    rm -f $r/radeon_freebsd.c $r/radeon_trace_freebsd.h $r/*_reg_safe.h
    cc -o mkregtable $r/mkregtable.c
    for t in r100 r200 r300 r420 rn50 rs600 rv515 r600 evergreen cayman; do
      ./mkregtable $r/reg_srcs/$t > $r/''${t}_reg_safe.h
    done
    rm mkregtable
  '';
  # nouveau from linux 6.14, the release drm-kmod's drm core follows, in a copy of the
  # drm-kmod tree with the ch7006 and sil164 headers nouveau's nv04 tv-out includes
  linux614Src = pkgs.fetchurl {
    url = "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.14.tar.xz";
    hash = "sha256-opS2g+exYbsFF7sy7H7R0up2A9+6utE1Fw7RLQDEdnA=";
  };
  # the ThinkPad X13s's device tree, whose sc8280xp tree has the video decoder nodes from 7.3 on
  linux73Src = pkgs.fetchurl {
    url = "https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.3.tar.xz";
    hash = "sha256-hzY8JPEOBjIes2J2VSEJTpRHH2v/i84taz5A858ASVM=";
  };
  drmKmodNouveauSrc = pkgs.runCommand "puredarwin-drm-kmod-nouveau-src" {
    nativeBuildInputs = [ pkgs.xz ];
  } ''
    cp -r ${drmKmodSrc} $out
    chmod -R u+w $out
    tar -xJf ${linux614Src} --strip-components=1 -C $out \
      linux-6.14/drivers/gpu/drm/nouveau \
      linux-6.14/include/drm/i2c/ch7006.h linux-6.14/include/drm/i2c/sil164.h
    cd $out
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/linux-nouveau-pd.patch}
    # PD's clean-room headers take the place of three whose history could not be settled
    cp -r ${../../src/Kernel/fbsdkpi/drm/nouveau}/. drivers/gpu/drm/nouveau/
    chmod -R u+w drivers/gpu/drm/nouveau
  '';
  # the display register fields of rdna 4, made from AMD's MIT register database
  amdDcn401Registers = pkgs.callPackage ../pkgs/gpu/amd-dcn401-registers.nix { drmKmod = drmKmodSrc.src; };
  # one tree for every drm driver and the shared linuxkpi: the drm core is the same in all of them, the
  # per-driver patches only touch their own driver
  drmKmodAllSrc = pkgs.runCommand "puredarwin-drm-kmod-all-src" {
    nativeBuildInputs = [ pkgs.xz pkgs.stdenv.cc ];
  } ''
    cp -r ${drmKmodSrc.src} $out
    chmod -R u+w $out
    cd $out
    grep -v '^#' ${../../src/Kernel/fbsdkpi/drm/drm-kmod-remove.txt} | while read -r f; do
      rm -rf "$f"
    done
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-pd.patch}
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-i915-pd.patch}
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-radeon-pd.patch}
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/drm-kmod-rdna4-pd.patch}
    cp ${amdDcn401Registers}/dcn_4_1_0_sh_mask.h drivers/gpu/drm/amd/include/asic_reg/dcn/
    r=drivers/gpu/drm/radeon
    rm -f $r/radeon_freebsd.c $r/radeon_trace_freebsd.h $r/*_reg_safe.h
    cc -o mkregtable $r/mkregtable.c
    for t in r100 r200 r300 r420 rn50 rs600 rv515 r600 evergreen cayman; do
      ./mkregtable $r/reg_srcs/$t > $r/''${t}_reg_safe.h
    done
    rm mkregtable
    tar -xJf ${linux614Src} --strip-components=1 -C $out \
      linux-6.14/drivers/gpu/drm/nouveau \
      linux-6.14/include/drm/i2c/ch7006.h linux-6.14/include/drm/i2c/sil164.h
    patch -p1 < ${../../src/Kernel/fbsdkpi/drm/linux-nouveau-pd.patch}
    cp -r ${../../src/Kernel/fbsdkpi/drm/nouveau}/. drivers/gpu/drm/nouveau/
    chmod -R u+w drivers/gpu/drm/nouveau
  '';
  mkDrmKext = kexts: args: (mkPureDarwinBuild ({ src = drmKextSource kexts; } // args // {
    extraCmakeFlags = (kextsOnlyArgs (if (args.puredarwinArch or "x86_64") == "arm64"
      then xnuHeadersArm64Build else xnuHeadersBuild)).extraCmakeFlags ++ (args.extraCmakeFlags or [ ]);
    enableTools = false;
  })).overrideAttrs (old: {
    postPatch = (old.postPatch or "") + drmKextPostPatch;
  });
  # nvidia graphics from nv50 on, opt-in with the pdnouveau=1 boot-arg
  drmNouveauBuild = mkDrmKext [ "PDDRMnouveau" ] {
    pname = "puredarwin-drm-nouveau";
    buildTargets = [ "PDDRMnouveau.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMnouveau.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # nvidia-drm from NVIDIA's 580 package over PDNVLoader's modeset core, for the cards the blob drives
  drmNvidiaBuild = mkDrmKext [ "PDDRMnvidia" ] {
    src = drmKextSourceWith [ "PDDRMnvidia" ] [ "PDNVLoader" ];
    pname = "puredarwin-drm-nvidia";
    buildTargets = [ "PDDRMnvidia.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMnvidia.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" "-DPD_NVIDIA_DRM_DIR=${pd.x86_64.nvidiaDrmSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # nvidia-uvm from NVIDIA's 580 package (its MIT files) over linuxkpi and PDNVLoader, what CUDA opens
  nvUvmBuild = mkDrmKext [ "PDNVUVM" "PDDRMnvidia" "PDNVLoader" "IOPCIFamily" ] {
    pname = "puredarwin-nvidia-uvm";
    # PDNVLoader too: PDNVUVM links against it, so its side of the link is checked with it
    buildTargets = [ "PDNVUVM.kext" "PDNVLoader.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDNVUVM.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" "-DPD_NVIDIA_UVM_DIR=${pd.x86_64.nvidiaUvmSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # meta.license and the WHENCE licence files of a firmware package made from linux-firmware
  linuxFirmwareLicence = pkgs.callPackage ../licences/linux-firmware.nix { };
  # gsp firmware for turing (tu1xx), ampere ga10x (ga107 is the rtx 2050) and ada ad10x, only
  # the 535.113.01 release linux 6.14's nouveau asks for. fermi needs none.
  nouveauFirmware = pkgs.runCommand "puredarwin-nouveau-firmware" (linuxFirmwareLicence [ "LICENCE.nvidia" ]) ''
    fw=$out/Library/Firmware/nvidia
    mkdir -p $fw
    src=${pkgs.linux-firmware}/lib/firmware/nvidia
    for chip in tu102 tu104 tu106 tu10x tu116 tu117 ga102 ga103 ga104 ga106 ga107 \
      ad102 ad103 ad104 ad106 ad107; do
      [ -e "$src/$chip" ] || continue
      # resolved, turing's gr/fecs_bl.bin links into gm200, which isn't shipped
      cp -rL "$src/$chip" "$fw/"
    done
    # gm20b (tegra x1) loads acr, pmu and gr images, some of them links to other chips
    cp -rL "$src/gm20b" "$fw/"
    # pascal's signed acr, gr, sec2 and nvdec images link into gp102 and gm200, so copy them resolved
    for chip in gp100 gp102 gp104 gp106 gp107 gp108; do
      [ -e "$src/$chip" ] || continue
      cp -rL "$src/$chip" "$fw/"
    done
    chmod -R u+w $fw
    find $fw -name '*-570.*' -delete
    find $fw -name '*.zst' -exec ${pkgs.zstd}/bin/zstd -dq --rm {} \;
    find $fw -name '*.xz' -exec ${pkgs.xz}/bin/xz -dq {} \;
    # the chips of a family share most images, 400 MB of repeats: each is kept once, the others link to it
    (cd $fw && find . -type f -exec sha256sum {} + | sort) | while read -r sum f; do
      if [ "$sum" = "''${prev-}" ]; then ln -srf "$fw/$first" "$fw/$f"; else prev=$sum first=$f; fi
    done
    cp ${pkgs.linux-firmware.src}/LICENCE.nvidia $fw/LICENCE.nvidia 2>/dev/null || \
      cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.nvidia $fw/LICENCE.nvidia
  '';
  # board device trees, built out of tree from the linux 6.14 tarball
  dtbTegra210P2371_2180 = pd.x86_64.dtbTegra210P2371_2180;
  dtbSc8280xpX13s = pd.x86_64.dtbSc8280xpX13s;
  # the gm20b slice of it for the jetson tx1's ramdisk, which has no room for the gsp images
  nouveauFirmwareGm20b = pkgs.runCommand "puredarwin-nouveau-firmware-gm20b" { } ''
    mkdir -p $out/Library/Firmware/nvidia
    cp -rL ${nouveauFirmware}/Library/Firmware/nvidia/gm20b $out/Library/Firmware/nvidia/
    cp ${nouveauFirmware}/Library/Firmware/nvidia/LICENCE.nvidia $out/Library/Firmware/nvidia/
  '';
  # the tegra210 xusb falcon image PDTegraXUSB loads, under the same nvidia licence as gm20b
  tegra210XusbFirmware = pkgs.runCommand "puredarwin-tegra210-xusb-firmware" { } ''
    mkdir -p $out/Library/Firmware/nvidia/tegra210
    cp ${pkgs.linux-firmware.src}/nvidia/tegra210/xusb.bin $out/Library/Firmware/nvidia/tegra210/
    cp ${pkgs.linux-firmware.src}/LICENCE.nvidia $out/Library/Firmware/nvidia/LICENCE.nvidia 2>/dev/null || \
      cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.nvidia $out/Library/Firmware/nvidia/LICENCE.nvidia
  '';
  # nouveau on arm64 for tegra210's gm20b, a device tree platform device, opt-in with pdnouveau=1
  drmNouveauArm64Build = mkDrmKext [ "PDDRMnouveau" "PDDRMDri" ] {
    pname = "puredarwin-drm-nouveau-arm64";
    buildTargets = [ "PDDRMnouveau.kext" "PDDRMDri.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMnouveau.kext" "PDDRMDri.kext" ];
    enableIOGraphicsFamily = true;
    puredarwinArch = "arm64";
    inherit arm64CrossToolchain;
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodNouveauSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # i915 for gen7, gen9 and gen12+ intel graphics, attaches unless pdi915=0
  drmI915Build = mkPureDarwinBuild {
    pname = "puredarwin-drm-i915";
    src = kextsSource;
    buildTargets = [ "PDDRMi915.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMi915.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # the amdgpu kext, built apart from the boot kexts and loaded from the
  # auxiliary kernel collection
  drmAmdgpuBuild = mkDrmKext [ "PDDRMamdgpu" ] {
    pname = "puredarwin-drm-amdgpu";
    buildTargets = [ "PDDRMamdgpu.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMamdgpu.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" ];
    # report every compile error of a bring-up build at once
    ninjaFlags = [ "-k" "0" ];
  };
  # radeonkms for evergreen and northern islands (terascale 2), loaded from the aux KC
  drmRadeonBuild = mkDrmKext [ "PDDRMradeon" ] {
    pname = "puredarwin-drm-radeon";
    buildTargets = [ "PDDRMradeon.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMradeon.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # virtio-gpu as a drm device, the virtgpu uapi over IOVirtIOGPU
  drmVirtioBuild = mkDrmKext [ "PDDRMvirtio" ] {
    src = drmKextSourceWith [ "PDDRMvirtio" ] [ "IOVirtIOGPU" "IOVirtIOFamily" ];
    pname = "puredarwin-drm-virtio";
    buildTargets = [ "PDDRMvirtio.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMvirtio.kext" ];
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # the adreno drm driver for arm64, the fbsdkpi layer's first arm64 user
  drmMsmArm64Build = mkDrmKext [ "PDDRMmsm" "PDDRMDri" ] {
    pname = "puredarwin-drm-msm-arm64";
    buildTargets = [ "PDDRMmsm.kext" "PDDRMDri.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMmsm.kext" "PDDRMDri.kext" ];
    enableIOGraphicsFamily = true;
    puredarwinArch = "arm64";
    inherit arm64CrossToolchain;
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  # the h616/h618 mali-g31 over the panfrost uapi, opt-in with the pdpanfrost=1 boot-arg
  drmPanfrostArm64Build = mkDrmKext [ "PDDRMpanfrost" "PDDRMDri" ] {
    pname = "puredarwin-drm-panfrost-arm64";
    buildTargets = [ "PDDRMpanfrost.kext" "PDDRMDri.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "PDDRMpanfrost.kext" "PDDRMDri.kext" ];
    enableIOGraphicsFamily = true;
    puredarwinArch = "arm64";
    inherit arm64CrossToolchain;
    extraCmakeFlags = [ "-DPD_DRMKMOD_DIR=${drmKmodSrc}" ];
    ninjaFlags = [ "-k" "0" ];
  };
  iographicsBuild = mkPureDarwinBuild {
    pname = "puredarwin-iographics";
    src = kextsSource;
    buildTargets = [ "IOGraphicsFamily.kext" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installKexts = true;
    installKextNames = [ "IOGraphicsFamily.kext" ];
    enableIOGraphicsFamily = true;
  };
in
{ inherit amdDcn401Registers drmAmdgpuBuild drmI915Build drmKmodAllSrc drmKmodI915Src drmKmodNouveauSrc drmKmodRadeonSrc drmKmodSrc
    drmMsmArm64Build drmNouveauArm64Build drmNouveauBuild drmNvidiaBuild drmPanfrostArm64Build drmRadeonBuild
    drmVirtioBuild dtbSc8280xpX13s dtbTegra210P2371_2180 iographicsBuild linux614Src linux73Src linuxFirmwareLicence
    mkDrmKext nouveauFirmware nouveauFirmwareGm20b nvUvmBuild tegra210XusbFirmware; }
