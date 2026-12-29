# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# gpu-images.nix - the dev shell, the GPU firmware sets and the GPU, Secure Boot and NVIDIA images.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) amdDcn401Registers darwinCrossToolchain drmAmdgpuBuild drmI915Build drmNouveauBuild drmNvidiaBuild
    drmRadeonBuild drmVirtioBuild elftransBuild iig kc-tools kernelBuild kernelSource kextsBuild lib
    libdrmAmdgpuBuild libdrmVirtgpuBuild libelfBuild libvaBuild linuxFirmwareLicence linuxPackages mesaGpuBuild
    mesaVenusDrmBuild mesaVenusWaylandBuild nativeLd nativeMigcom nativeUnifdef nouveauFirmware nvUvmBuild pd
    pd-sb-key pkgs system userlandBuild vulkanLoaderNoxBuild vulkanToolsNoxBuild xnu-loader;
  devShell = pkgs.mkShell ({
    packages = [
      iig
      pkgs.cmake
      pkgs.ninja
      pkgs.bison
      pkgs.flex
      pkgs.perl
      pkgs.bash
      pkgs.ed
      pkgs.unifdef
      pkgs.tcsh
      pkgs.pax
      pkgs.coreutils
      pkgs.findutils
      pkgs.gawk
      pkgs.gnused
      pkgs.clang
      pkgs.ruby
    ] ++ [
      darwinCrossToolchain
      nativeMigcom
      nativeUnifdef
      pkgs.libuuid
    ];
  } // {
    NIX_DARWIN_TOOLCHAIN_DIR = "${darwinCrossToolchain}/bin";
    NIX_NATIVE_LD_PATH = "${nativeLd}/bin/ld";
    NIX_HOST_CC_PATH = "${pkgs.clang}/bin/clang";
    NIX_MIGCOM_PATH = "${nativeMigcom}/bin/migcom";
    NIX_UNIFDEF_PATH = "${nativeUnifdef}/bin/unifdef";
    PUREDARWIN_TCC_SOURCE = "${pkgs.tinycc.src}";
    shellHook = ''
      export CMAKE_TOOLCHAIN_FILE="$PWD/cmake/nix-toolchain.cmake"
      echo "PureDarwin Nix kernel shell: cmake/nix-toolchain.cmake and cached native ld/migcom/unifdef are active."
    '';
  });
  # amdgpu firmware from linux-firmware, per gpu family (the file prefixes
  # of its gc, psp, sdma, dcn and vcn ip versions), into
  # /Library/Firmware/amdgpu where the kext loads it by name. AMD's licence
  # allows redistribution, LICENSE.amdgpu goes along.
  amdgpuFirmwareFamilies = {
    granite-ridge = [ "gc_10_3_6" "psp_13_0_5" "sdma_5_2_6" "dcn_3_1_5" "vcn_3_1_2" ];
    mendocino = [ "gc_10_3_7" "psp_13_0_8" "sdma_5_2_7" "dcn_3_1_6" "vcn_3_1_2" ];
    # navi 2x and renoir predate ip discovery, their firmware files carry the codename
    navi10 = [ "navi10_" ];
    navi12 = [ "navi12_" ];
    navi14 = [ "navi14_" ];
    navi21 = [ "sienna_cichlid" ];
    navi22 = [ "navy_flounder" ];
    navi23 = [ "dimgrey_cavefish" ];
    navi24 = [ "beige_goby" ];
    renoir = [ "renoir" "green_sardine" ];
    # rembrandt (radeon 680m and 660m) also predates ip discovery in its firmware names
    rembrandt = [ "yellow_carp" ];
    # 780M and 760M (Phoenix, Hawk Point), RDNA 3 iGPUs
    phoenix = [ "gc_11_0_1" "gc_11_0_4" "psp_13_0_4" "psp_13_0_11" "sdma_6_0_1" "dcn_3_1_4" "vcn_4_0_2" ];
    # RDNA 3.5 iGPUs: 880M and 890M (Strix Point), Strix Halo, Krackan, psp_14_0_2 and 3 are RDNA 4 dGPUs
    strix-point = [ "gc_11_5_" "psp_14_0_0" "psp_14_0_1" "psp_14_0_4" "psp_14_0_5" "sdma_6_1_" "dcn_3_5" "vcn_4_0_5" "vpe_6_1_" ];
    # navi 31 (radeon rx 7900 xt and xtx), its gc, psp, smu, sdma, dcn and vcn ip versions
    navi31 = [ "gc_11_0_0" "psp_13_0_0" "smu_13_0_0" "sdma_6_0_0" "dcn_3_2_0" "vcn_4_0_0" ];
    # navi 32 (radeon rx 7800 xt), the files the driver asked for on it
    navi32 = [ "gc_11_0_3" "psp_13_0_10" "smu_13_0_10" "sdma_6_0_3" "dcn_3_2_0" "vcn_4_0_0" ];
    # navi 33 (radeon rx 7600 and 7700s), its gc, psp, smu, sdma, dcn and vcn ip versions
    navi33 = [ "gc_11_0_2" "psp_13_0_7" "smu_13_0_7" "sdma_6_0_2" "dcn_3_2_1" "vcn_4_0_4" ];
    # navi 44 (radeon rx 9060 xt) and navi 48 (rx 9070 and 9070 xt), without the vcn 5 images, video is not built
    navi44 = [ "gc_12_0_0" "psp_14_0_2" "smu_14_0_2" "sdma_7_0_0" "dcn_4_0_1" ];
    navi48 = [ "gc_12_0_1" "psp_14_0_3" "smu_14_0_3" "sdma_7_0_1" "dcn_4_0_1" ];
    # raven ridge and picasso apus (vega 3, 8 and 11) predate ip discovery, codename files
    raven = [ "raven_" "raven2_" "picasso_" ];
    # gcn2 (sea islands) also predates ip discovery: the kaveri, kabini and mullins apus, bonaire and hawaii dgpus
    kaveri = [ "kaveri_" ];
    kabini = [ "kabini_" ];
    mullins = [ "mullins_" ];
    bonaire = [ "bonaire_" ];
    hawaii = [ "hawaii_" ];
    # polaris (gcn4, rx 400 and 500) and vega m predate ip discovery, codename files
    polaris10 = [ "polaris10_" ];
    polaris11 = [ "polaris11_" ];
    polaris12 = [ "polaris12_" ];
    vegam = [ "vegam_" ];
  };
  # families: a list of amdgpuFirmwareFamilies names, or "all"
  mkAmdgpuFirmware = families: let
    prefixes = if families == "all" then [ "" ]
      else lib.unique (lib.concatMap (f: amdgpuFirmwareFamilies.${f}) families);
    tag = if families == "all" then "all" else lib.concatStringsSep "-" families;
  in pkgs.runCommand "puredarwin-amdgpu-firmware-${tag}" { meta.license = pkgs.linux-firmware.meta.license; } ''
    fw=$out/Library/Firmware/amdgpu
    mkdir -p $fw
    for p in ${lib.escapeShellArgs prefixes}; do
      for src in ${pkgs.linux-firmware}/lib/firmware/amdgpu/"$p"*; do
        [ -e "$src" ] || continue
        name=$(basename "$src")
        case "$src" in
          *.zst) ${pkgs.zstd}/bin/zstd -dqf "$src" -o "$fw/''${name%.zst}" ;;
          *.xz) ${pkgs.xz}/bin/xz -dc "$src" > "$fw/''${name%.xz}" ;;
          *) cp -L "$src" "$fw/" ;;
        esac
      done
    done
    cp ${pkgs.linux-firmware.src}/LICENSES/LICENSE.amdgpu $fw/LICENSE.amdgpu
  '';
  # the test images, by their name in the tests set and their package name in image-contents.nix
  testImageNames = {
    cg = "image-cg-test";
    frameworks = "image-frameworks-test";
    tools = "image-tools-test";
    aux = "image-aux-test";
    login = "image-login-test";
  };
  # the images built on image-wayland-minimal bring their own aux KC instead of the default one
  dropGpuDefaults = builtins.filter (p: !(builtins.elem p gpuDefaultPackages));
  # the radeon microcode northern islands and rv730 ask for (pfp, me, mc, smc, rlc and uvd), into
  # /Library/Firmware/radeon. AMD's licence allows redistribution, LICENSE.radeon goes along.
  radeonFirmware = pkgs.runCommand "puredarwin-radeon-firmware" (linuxFirmwareLicence [ "LICENSE.radeon" ]) ''
    fw=$out/Library/Firmware/radeon
    mkdir -p $fw
    for n in BARTS_pfp BARTS_me BARTS_mc BARTS_smc TURKS_pfp TURKS_me TURKS_mc TURKS_smc \
      CAICOS_pfp CAICOS_me CAICOS_mc CAICOS_smc BTC_rlc SUMO_uvd \
      RV730_pfp RV730_me RV730_smc R700_rlc RV710_uvd; do
      for src in ${pkgs.linux-firmware}/lib/firmware/radeon/$n.bin*; do
        [ -e "$src" ] || continue
        case "$src" in
          *.zst) ${pkgs.zstd}/bin/zstd -dqf "$src" -o "$fw/$n.bin" ;;
          *.xz) ${pkgs.xz}/bin/xz -dc "$src" > "$fw/$n.bin" ;;
          *) cp -L "$src" "$fw/$n.bin" ;;
        esac
      done
      [ -s "$fw/$n.bin" ] || { echo "missing radeon/$n.bin"; exit 1; }
    done
    cp ${pkgs.linux-firmware.src}/LICENSES/LICENSE.radeon $fw/LICENSE.radeon 2>/dev/null || \
      cp ${pkgs.linux-firmware.src}/LICENSE.radeon $fw/LICENSE.radeon
  '';
  # the display firmware (DMC) for gemini lake, tiger lake and rocket lake, i915 asks
  # for i915/<name> and the kext reads /Library/Firmware/i915/<name>
  i915Firmware = pkgs.runCommand "puredarwin-i915-firmware" { meta.license = pkgs.linux-firmware.meta.license; } ''
    fw=$out/Library/Firmware/i915
    mkdir -p $fw
    # DMC for gen9 to MTL (cfl and cml load kbl's, ehl and jsl icl's, arl mtl's), GuC and HuC for gen12 and MTL, MTL's GSC
    for src in ${pkgs.linux-firmware}/lib/firmware/i915/{skl,kbl,bxt,glk,icl,tgl,rkl,adls,adlp,mtl}_dmc* \
        ${pkgs.linux-firmware}/lib/firmware/i915/{tgl,adlp,mtl}_{guc,huc}* \
        ${pkgs.linux-firmware}/lib/firmware/i915/mtl_gsc*; do
      [ -e "$src" ] || continue
      name=$(basename "$src")
      case "$src" in
        *.zst) ${pkgs.zstd}/bin/zstd -dqf "$src" -o "$fw/''${name%.zst}" ;;
        *.xz) ${pkgs.xz}/bin/xz -dc "$src" > "$fw/''${name%.xz}" ;;
        *) cp -L "$src" "$fw/" ;;
      esac
    done
    cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.i915 $fw/LICENCE.i915 2>/dev/null || \
      cp ${pkgs.linux-firmware.src}/LICENSES/LICENSE.i915 $fw/LICENSE.i915
  '';
  # an /etc/neuswc.env, PureDarwin's own
  pdNeuswcEnv = text: pkgs.writeTextFile {
    name = "neuswc.env";
    destination = "/etc/neuswc.env";
    inherit text;
    meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ];
  };
  # pd-gfxinfo: which driver owns the display, /dev/dri, and neuswc's path lines
  gfxInfoTool = pkgs.runCommand "puredarwin-gfxinfo" { meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ]; } ''
    mkdir -p $out/usr/bin $out/etc
    cat > $out/usr/bin/pd-gfxinfo <<'EOF'
    #!/bin/sh
    echo "== framebuffers and gpu drivers"
    ioreg -l -w0 | grep -E '"IOClass" = "(PDDRMi915|PDDRMamdgpu|PDDRMFramebuffer[A-Za-z0-9]*|IOGOPFramebuffer)"' | sort | uniq -c
    echo "== /dev/dri"
    ls -l /dev/dri 2>&1
    echo "== neuswc"
    grep -E '^neuswc:|^IOFramebuffer:' /var/log/neuswc.log 2>/dev/null || echo "no /var/log/neuswc.log"
    echo "== kernel"
    dmesg | grep -E 'PDDRMi915|PDDRMFramebuffer|IGD stolen|i915' | tail -20
    EOF
    chmod +x $out/usr/bin/pd-gfxinfo
  '';
  # neuswc composites with gles on crocus into the presenter's flip pair, argon_gfx=cpu
  # in the boot-args picks the cpu path for comparison, argon_trace=1 logs each present and
  # argon_stats=1 the frame statistics: off by default, the log is written from the compositor's
  # main thread and a slow disk stalled the desktop
  i915GlNeuswcEnv = pdNeuswcEnv ''
    args=$(sysctl -n kern.bootargs 2>/dev/null | tr ' ' '\n')
    gfx=$(echo "$args" | sed -n 's/^argon_gfx=//p')
    trace=$(echo "$args" | grep -qx argon_trace=1 && echo ARGON_GFX_TRACE=1 MESA_DEBUG=1)
    stats=$(echo "$args" | grep -qx argon_stats=1 && echo ARGON_GFX_STATS=1)
    NEUSWC_ENV="DYLD_LIBRARY_PATH=/usr/lib/pd-i915-mesa ARGON_GFX=''${gfx:-gles} $stats $trace SWC_WAIT_HW_FB=30"
    # the serial console in test vms, else where pd-gfxinfo reads it
    NEUSWC_LOG=/var/log/neuswc.log
    echo "$args" | grep -q '^serial=' && NEUSWC_LOG=/dev/console
  '';
  # crocus and iris gl libraries apart in pd-i915-mesa, pdgltri runs on them once at boot
  i915GlFiles = pkgs.runCommand "puredarwin-i915-gl-files" {
    # mesa's libraries and PureDarwin's test daemon
    meta.license = [ lib.licenses.mit lib.licenses.mpl20 lib.licenses.bsd2 ];
    passthru.licenceComponents = [ mesaGpuBuild ];
  } ''
    mkdir -p $out/usr/lib/pd-i915-mesa $out/usr/sbin $out/System/Library/LaunchDaemons
    cp -P ${mesaGpuBuild}/usr/lib/lib{EGL,GLESv2,GL,gallium}*.dylib $out/usr/lib/pd-i915-mesa/
    cat > $out/usr/sbin/pd-i915-gltest <<'EOF2'
    #!/bin/zsh
    sleep 20
    echo "gltest: gles triangle on intel"
    DYLD_LIBRARY_PATH=/usr/lib/pd-i915-mesa /usr/sbin/pdgltri 2>&1 | sed 's/^/gltest: /'
    echo "gltest: done"
    EOF2
    chmod 755 $out/usr/sbin/pd-i915-gltest
    cat > $out/System/Library/LaunchDaemons/org.puredarwin.i915gltest.plist <<EOF
    <?xml version="1.0" encoding="UTF-8"?>
    <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
    <plist version="1.0">
    <dict>
    	<key>Label</key><string>org.puredarwin.i915gltest</string>
    	<key>ProgramArguments</key><array><string>/usr/sbin/pd-i915-gltest</string></array>
    	<key>RunAtLoad</key><true/>
    	<key>LaunchOnlyOnce</key><true/>
    	<key>StandardOutPath</key><string>/dev/console</string>
    	<key>StandardErrorPath</key><string>/dev/console</string>
    </dict>
    </plist>
    EOF
  '';
  # amdgpu, i915 and nouveau together: one aux KC (the kernel loads one per boot) with all
  # the drm kexts, PDDRMDri in the boot KC gives them one /dev/dri
  drmGpuKexts = pkgs.symlinkJoin {
    name = "puredarwin-kexts-gpu";
    paths = [ kextsBuild drmAmdgpuBuild drmI915Build drmNouveauBuild drmRadeonBuild drmVirtioBuild ];
  };
  kcGpuBuild = pkgs.callPackage ../pkgs/toolchain/kc.nix {
    kernel = kernelBuild;
    kexts = drmGpuKexts;
    kcTools = kc-tools.packages.${system}.default;
    # radeon takes the pre-GCN parts it lists at a higher score than amdgpu's catch-all, amdgpu the rest
    auxKexts = [ "PDDRM.kext" "PDDRMamdgpu.kext" "PDDRMi915.kext" "PDDRMnouveau.kext" "PDDRMradeon.kext" "PDDRMvirtio.kext" "PDFBSDiwlwifi.kext" "PDFBSDrtw88.kext" "PDFBSDiwn.kext" "PDFBSDrtwn.kext" "PDFBSDrun.kext" "PDFBSDix.kext" "PDFBSDaq.kext" "PDSerialHID.kext"
      # the MacroSilicon MS9133 usb display, matched only when one is plugged in
      "PDMS9133.kext" ];
  };
  # what every desktop image carries for the drm drivers: the combined aux KC and firmware
  gpuDefaultPackages = [ gpuAuxFiles (mkAmdgpuFirmware [ "granite-ridge" "mendocino" "navi10" "navi12" "navi14" "navi21" "navi22" "navi23" "navi24" "navi31" "navi32" "navi33" "navi44" "navi48" "raven" "renoir" "rembrandt" "phoenix" "strix-point" "kaveri" "kabini" "mullins" "polaris10" "polaris11" "polaris12" "vegam" ]) i915Firmware iwlwifiFirmwareBuild
    # the gsp firmware nouveau loads for turing, ampere and ada cards
    nouveauFirmware ];
  gpuAuxFiles = pkgs.runCommand "puredarwin-gpu-aux" {
    meta.license = with lib.licenses; [ bsd3 mpl20 bsd2 mit ];
    passthru.licenceComponents = [ amdDcn401Registers ];
  } ''
    mkdir -p $out/Library/KernelCollections
    cp ${kcGpuBuild}/aux.kc $out/Library/KernelCollections/AuxiliaryKernelExtensions.kc
  '';
  # CPU compositing, apps still get the gpu through the system mesa
  gpuNeuswcEnv = pdNeuswcEnv ''
    NEUSWC_ENV="ARGON_GFX=cpu SWC_WAIT_HW_FB=30"
    NEUSWC_LOG=/var/log/neuswc.log
  '';
  imageGpuBuild = linuxPackages.image-wayland-minimal.override (old: {
    kc = kcGpuBuild;
    # venus on the stock libdrm and PDDRMvirtio's render node, in place of the libdrm-virtgpu one
    extraPackages = builtins.filter (p: p != mesaVenusWaylandBuild && p != libdrmVirtgpuBuild)
      (dropGpuDefaults old.extraPackages) ++ [ mesaVenusDrmBuild userlandBuild gpuAuxFiles
      (mkAmdgpuFirmware [ "granite-ridge" "mendocino" "navi10" "navi12" "navi14" "navi21" "navi22" "navi23" "navi24" "navi31" "navi32" "navi33" "navi44" "navi48" "raven" "renoir" "rembrandt" "phoenix" "strix-point" "kaveri" "kabini" "mullins" "polaris10" "polaris11" "polaris12" "vegam" ]) i915Firmware gfxInfoTool
      radvFiles libdrmAmdgpuBuild libvaBuild vulkanLoaderNoxBuild vulkanToolsNoxBuild i915GlFiles i915GlNeuswcEnv pdgltriBuild libelfBuild nouveauFirmware
      radeonFirmware iwlwifiFirmwareBuild ]
      # Ladybird as the browser, and the Nox GTK stack image-wayland has with the libraries
      # WebKit and GTK load that the stripped base system leaves out, TLS through glib-networking
      # Ladybird links ffmpeg for media and sdl2 for audio, as on image-wayland
      ++ (with pd.x86_64; [ ladybird-app ffmpeg sdl2 gtk3Nox cairoNox cairoGobjectNox pangoNox harfbuzzNox libepoxyNox
        atspi2CoreNox dbusNox glib pcre2 libffi gettext libsoup sqlite libpsl nghttp2 libgcrypt
        libgpg-error libtasn1 libwebp gdkPixbuf libxml2 pixman fribidi expat gnutls nettle-shared
        glib-networking ])
      # sshd, and open, hdiutil and diskimagesd from appinstall, as on image-wayland: the stripped base system leaves them out
      ++ [ pd.x86_64.openssh pd.x86_64.appinstall ]
      # the command line and build tools image-wayland has: curl and git with their certificates, unzip, xz and bzip2 for
      # Archive Utility, the editors, and make,
      # cmake, meson and the autotools, so the image people download can fetch and build software
      ++ (with pd.x86_64; [ curl wget openssl pd.x86_64."certificates-bundle" git bash file nano less vim htop
        unzip zip bc xz bzip2 mandoc tcpdump gnumake bmake ninja cmake meson pkgconf gnum4 autoconf automake bison flex python perl ])
      # the /usr/lib dylibs macOS ships and downloaded apps link: sqlite3 and ncurses (iTerm2), panel and
      # edit (Blender's Python), xar (Sparkle's updater in VLC and iTerm2), APR and APR-util (iTerm2)
      ++ (with pd.x86_64; [ libsqlite3Dylib libncursesDylib libpanelDylib libeditDylib libxarDylib
        libexpatDylib libaprDylib libaprutilDylib ]);
    imageFileName = "puredarwin.img";
    # one disk for every x86 firmware: BIOS through the MBR stages, 64-bit UEFI by BOOTX64.EFI and 32-bit
    # UEFI by BOOTIA32.EFI on the same ESP, each picks its own; the kernel and KC are x86_64 either way
    legacyBoot = xnu-loader.packages.${linuxPackages.x86System}.legacy-boot.override { stage2Lba = 34; };
    extraLoaders = (old.extraLoaders or [ ]) ++ [
      { loader = linuxPackages.xnu-loader-ia32; efiBinary = "BOOTIA32.EFI"; }
    ];
    # every drm firmware family and the command line and build tools no longer fit the wayland-minimal root
    # perl and its library take about 70 MB of that
    rootMB = old.rootMB + 1500;
    bootArgs = "-v debug=0x210 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 -noprogress csr-active-config=0x23 dtrace_kernel_symbol_mode=1 fbsdkpi_debug=1 pdnouveau=1";
  });
  # the gpu image with the kernel and a shell on the serial port, for the virtio-gpu drm checks
  # with venus on the stock libdrm beside the shim one, picked by VK_ICD_FILENAMES, and vdrmsmoke
  vdrmTestFiles = pkgs.runCommand "puredarwin-vdrm-test-files" { } ''
    mkdir -p $out/usr/local/lib/vdrm $out/usr/local/share/vdrm $out/usr/local/bin
    cp ${mesaVenusDrmBuild}/usr/lib/libvulkan_virtio.dylib $out/usr/local/lib/vdrm/
    cp ${pd.x86_64.vdrmsmoke}/usr/local/bin/* $out/usr/local/bin/
    cp ${pd.x86_64.neuswcDrm}/bin/neuswc $out/usr/local/bin/neuswc-drm
    # Argon's session with neuswc on card0 in place of the IOFramebuffer one
    cat > $out/usr/local/bin/argon-drm-session <<'EOF'
    #!/bin/sh
    sed 's#/bin/neuswc #/usr/local/bin/neuswc-drm #' /usr/libexec/argon-session > /tmp/argon-drm-session
    exec sh /tmp/argon-drm-session "$@"
    EOF
    chmod 755 $out/usr/local/bin/argon-drm-session
    cat > $out/usr/local/share/vdrm/virtio_icd.json <<'EOF'
    {"file_format_version": "1.0.1", "ICD": {"library_path": "/usr/local/lib/vdrm/libvulkan_virtio.dylib", "api_version": "1.4.335"}}
    EOF
  '';
  imageVirtioDrmBuild = imageGpuBuild.override (old: {
    extraPackages = old.extraPackages ++ [ vdrmTestFiles ];
  });
  # Fedora's Microsoft-signed shim and the step that turns an image into its Secure Boot twin
  shimBuild = pd.x86_64.shim;
  shimIa32Build = pd.x86_64.shimIa32;
  mkSecureBootImage = image: pkgs.callPackage ../lib/secureboot.nix { shim = shimBuild; shimIa32 = shimIa32Build; } {
    inherit image;
    key = builtins.path { path = pd-sb-key; name = "pd-sb-key"; };
  };
  # the public half of the release MOK key, the private half is on the release hardware key
  mkSecureBootImageUnsigned = image: pkgs.callPackage ../lib/secureboot.nix { shim = shimBuild; shimIa32 = shimIa32Build; } {
    inherit image;
    cert = ../secureboot/PUREDARWIN.cer;
  };
  # iwlwifi asks for bare names, the kext also looks in /Library/Firmware/iwlwifi.
  # the newest three api versions of each family the matched cards use, plus pnvm
  iwlwifiFirmwareBuild = pkgs.runCommand "puredarwin-iwlwifi-firmware" (linuxFirmwareLicence [ "LICENCE.iwlwifi_firmware" ]) ''
    fw=$out/Library/Firmware/iwlwifi
    mkdir -p $fw
    src=${pkgs.linux-firmware}/lib/firmware
    for fam in 3160 3168 7260 7265 7265D 8000C 8265 9000-pu-b0-jf-b0 9260-th-b0-jf-b0 cc-a0 Qu-b0-hr-b0 Qu-b0-jf-b0 \
        Qu-c0-hr-b0 Qu-c0-jf-b0 QuZ-a0-hr-b0 QuZ-a0-jf-b0 ty-a0-gf-a0 so-a0-gf-a0 \
        so-a0-gf4-a0 bz-b0-fm-c0 gl-c0-fm-c0; do
      for f in $(ls $src | grep -E "^iwlwifi-$fam-c?[0-9]+\.ucode(\.zst|\.xz)?$" | sort -V | tail -3) \
          $(ls $src | grep -E "^iwlwifi-$fam\.pnvm(\.zst|\.xz)?$"); do
        case "$f" in
          *.zst) ${pkgs.zstd}/bin/zstd -dqf "$src/$f" -o "$fw/''${f%.zst}" ;;
          *.xz) ${pkgs.xz}/bin/xz -dc "$src/$f" > "$fw/''${f%.xz}" ;;
          *) cp -L "$src/$f" "$fw/" ;;
        esac
      done
    done
    cp ${pkgs.linux-firmware.src}/LICENSES/LICENCE.iwlwifi_firmware $fw/LICENCE.iwlwifi_firmware
  '';
  # radv on /dev/dri and its icd, the same files the system mesa carries
  radvFiles = pkgs.runCommand "puredarwin-radv-files" { passthru.licenceComponents = [ mesaGpuBuild ]; } ''
    mkdir -p $out/usr/lib $out/usr/share/vulkan/icd.d
    cp ${mesaGpuBuild}/usr/lib/libvulkan_radeon.dylib $out/usr/lib/
    cp ${mesaGpuBuild}/usr/share/vulkan/icd.d/radeon_icd.x86_64.json $out/usr/share/vulkan/icd.d/
    cp ${mesaGpuBuild}/usr/lib/libvulkan_intel.dylib $out/usr/lib/
    cp ${mesaGpuBuild}/usr/share/vulkan/icd.d/intel_icd.x86_64.json $out/usr/share/vulkan/icd.d/
  '';
  pdnvprobeBuild = pd.x86_64.pdnvprobe;
  # NVIDIA's 580 driver on PDNVLoader: the unmodified package, the Linux programs elftrans runs it with,
  # and the image that carries them
  nvidia580 = pd.x86_64.nvidia580;
  pdnvvkBuild = pd.x86_64.pdnvvk;
  nvidiaLinuxRoot = pd.x86_64.nvidiaLinuxRoot;
  # PDNVLoader in the boot collection, nvidia-drm over it in the auxiliary one with the other drm drivers
  kcNvidiaBuild = kcGpuBuild.override (old: {
    extraKexts = [ "PDNVLoader.kext" ];
    kexts = pkgs.symlinkJoin { name = "puredarwin-kexts-nvidia"; paths = [ drmGpuKexts drmNvidiaBuild nvUvmBuild ]; };
    # nvidia-uvm beside nvidia-drm, what CUDA opens as /dev/nvidia-uvm
    auxKexts = old.auxKexts ++ [ "PDDRMnvidia.kext" "PDNVUVM.kext" ];
  });
  # the aux KC is linked against its boot KC, the kernel refuses image-gpu's on this one
  nvidiaAuxFiles = pkgs.runCommand "puredarwin-nvidia-aux" { meta.license = gpuAuxFiles.meta.license; } ''
    mkdir -p $out/Library/KernelCollections
    cp ${kcNvidiaBuild}/aux.kc $out/Library/KernelCollections/AuxiliaryKernelExtensions.kc
  '';
  imageNvidiaBuild = imageGpuBuild.override (old: {
    kc = kcNvidiaBuild;
    # with X11 programs, as image-wayland has them
    extraPackages = map (p: if p == pd.x86_64.neuswc then pd.x86_64.neuswcXwayland else p)
        (builtins.filter (p: p != gpuAuxFiles) old.extraPackages)
      ++ (with pd.x86_64; [ xwayland libxcvt libxshmfence xkbcomp ])
      ++ [ nvidiaAuxFiles elftransBuild nvidia580 nvidiaLinuxRoot pdnvprobeBuild ]
      # pd-selftest and the Python it runs on, which the wayland-minimal base leaves out
      ++ [ pd.x86_64.python pd.x86_64."pd-selftest" ];
    imageFileName = "puredarwin-nvidia.img";
    # as image-wayland has it, for a Linux system with Steam
    rootMB = 14000;
    bootArgs = "-v debug=0x210 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 -noprogress csr-active-config=0x23 dtrace_kernel_symbol_mode=1 fbsdkpi_debug=1";
  });
  pdgltriBuild = pd.x86_64.pdgltri;
  # neuswc composites with GL on radeonsi (gles) or with pixman (cpu)
  neuswcEnv = gfx: pdNeuswcEnv ''
    NEUSWC_ENV="ARGON_GFX=${gfx} SWC_WAIT_HW_FB=30"
    NEUSWC_LOG=/dev/console
  '';
in
{ inherit amdgpuFirmwareFamilies devShell drmGpuKexts dropGpuDefaults gfxInfoTool gpuAuxFiles gpuDefaultPackages
    gpuNeuswcEnv i915Firmware i915GlFiles i915GlNeuswcEnv imageGpuBuild imageNvidiaBuild imageVirtioDrmBuild
    iwlwifiFirmwareBuild kcGpuBuild kcNvidiaBuild mkAmdgpuFirmware mkSecureBootImage mkSecureBootImageUnsigned
    neuswcEnv nvidia580 nvidiaAuxFiles nvidiaLinuxRoot pdNeuswcEnv pdgltriBuild pdnvprobeBuild pdnvvkBuild
    radeonFirmware radvFiles shimBuild shimIa32Build testImageNames vdrmTestFiles; }
