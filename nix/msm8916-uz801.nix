# msm8916-uz801.nix - the UZ801 4G USB stick (Qualcomm MSM8916): its boot images, open firmware chain, device tree,
# board tools and the runner that RAM-boots it from lk2nd
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# p: the flake's package set by output name (kc-arm64-msm8916, ramdisk-arm64-sun50i, ...)
# configdPackages: the arm64 userland with configd (zsh, toybox, Security, SystemConfiguration, fastfetch)
{ pkgs, lib, system, xnu-loader, p, configdPackages }:

let
  src = ../src/Boards/msm8916-uz801;
  cc = "${p.arm64-cross-toolchain}/bin/arm64-apple-darwin20.4-clang";
  sdk = "${p.apple-sdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";

  # upstream projects, fetched at build time and never kept in the tree:
  # TF-A (BSD-3-Clause), lk2nd (MIT and BSD), qtestsign (GPL-2.0, a host-side signing tool only)
  tfa = pkgs.fetchFromGitHub {
    owner = "ARM-software"; repo = "arm-trusted-firmware";
    rev = "da5a281eeb92cce4a3403f1d28c53672537d4e99";
    hash = "sha256-AcEXvYh925xm5J/StX9ZM1GWxLMHkK2iVjCPENp5MHA=";
  };
  lk2nd = pkgs.fetchFromGitHub {
    owner = "msm8916-mainline"; repo = "lk2nd";
    rev = "fd380ac637d1af38598e3f3c5321d4c962b96315";
    hash = "sha256-fqQN8Mm9KmYb6G/b7Nb9fuYS+jH8JkCqHEmVkd5aZaE=";
  };
  qtestsign = pkgs.fetchFromGitHub {
    owner = "msm8916-mainline"; repo = "qtestsign";
    rev = "0eef3b552b1ada848f22bad38ab2e40407307c5b";
    hash = "sha256-IQ9VuGcFSJSt/gSVSR7mlusxEzOZkosjb01FACN1ZB8=";
  };

  # the board's Linux device tree (GPL), fetched at build time and never kept here: msm8916-mainline's
  # v6.6 tree, the one OpenStick's v3 image was built from. Only the qcom dts, the dt-bindings headers
  # and the one uapi header they include are kept
  boardDts = pkgs.fetchzip {
    name = "msm8916-mainline-linux-dts-v6.6";
    url = "https://github.com/msm8916-mainline/linux/archive/refs/tags/v6.6-msm8916.tar.gz";
    hash = "sha256-a4dXMkbJNB2o4vYubZMXMvmXKxYHeTytNbO/2jyFuKo=";
    postFetch = ''
      mkdir -p $TMPDIR/keep/arch/arm64/boot/dts $TMPDIR/keep/include/uapi/linux
      mv $out/arch/arm64/boot/dts/qcom $TMPDIR/keep/arch/arm64/boot/dts/
      mv $out/include/dt-bindings $TMPDIR/keep/include/
      mv $out/include/uapi/linux/input-event-codes.h $TMPDIR/keep/include/uapi/linux/
      mv $out/COPYING $TMPDIR/keep/
      rm -rf $out; mv $TMPDIR/keep $out
    '';
  };
  # Pronto's firmware and an NV table from linux-firmware (qcom/apq8016, the DragonBoard 410c's; WHENCE:
  # "Redistributable. See LICENSE.qcom and qcom/NOTICE.txt"), the same MSM8916 WCNSS the stick runs
  linuxFirmware = name: hash: pkgs.fetchurl {
    url = "https://gitlab.com/kernel-firmware/linux-firmware/-/raw/20241210/${name}";
    inherit hash;
  };
  wcnssMbn = linuxFirmware "qcom/apq8016/wcnss.mbn" "sha256-jKj3chmMhb5Q2kkU8RmC/3nkOrvLx5KDcm0CCNvcZME=";
  wcnssNv = linuxFirmware "qcom/apq8016/WCNSS_qcom_wlan_nv_sbc.bin" "sha256-bdfU9z9KCKUbeTvWLokXz+/Z2E06OhTpq6Uese/QS5Y=";
  # PDQcomWCNSS reads the split form: wcnss.mdt (headers and hash segment) and wcnss.bNN per segment
  wcnssFirmware = pkgs.runCommand "puredarwin-msm8916-wcnss-firmware" { nativeBuildInputs = [ pkgs.python3 ]; } ''
    mkdir -p $out
    python3 - ${wcnssMbn} $out <<'PY'
    import struct, sys
    d = open(sys.argv[1], 'rb').read()
    phoff, = struct.unpack_from('<I', d, 28)
    phnum, = struct.unpack_from('<H', d, 44)
    segs = [struct.unpack_from('<8I', d, phoff + 32 * i) for i in range(phnum)]
    mdt = bytes()
    for i, (t, off, va, pa, fs, ms, fl, al) in enumerate(segs):
        if fs == 0:
            continue
        open('%s/wcnss.b%02d' % (sys.argv[2], i), 'wb').write(d[off:off + fs])
        # the headers and the hash segment (segments 0 and 1, type null) make up the metadata
        if t == 0:
            mdt += d[off:off + fs]
    open(sys.argv[2] + '/wcnss.mdt', 'wb').write(mdt)
    PY
    cp ${wcnssNv} $out/WCNSS_qcom_wlan_nv.bin
  '';
  # the Adreno 306 microcode, from linux-firmware (LICENSE.qcom)
  a300 = name: linuxFirmware "qcom/${name}";
  a300Pm4 = a300 "a300_pm4.fw" "sha256-94xX6HnpaiwM7uox29MPfx1FJvnIdugEgcZU8I2q7NM=";
  a300Pfp = a300 "a300_pfp.fw" "sha256-tuZkANRtUtw0PTcLlDYtVkp2WZS9pH3AJpYd1Hqcp6k=";

  # the board tree with PureDarwin's changes (src/Boards/msm8916-uz801/dt/uz801-puredarwin.dtsi), compiled here
  dtb = pkgs.runCommand "puredarwin-dtb-msm8916-uz801" { nativeBuildInputs = [ pkgs.dtc pkgs.stdenv.cc ]; } ''
    printf '#include "msm8916-yiming-uz801v3.dts"\n#include "uz801-puredarwin.dtsi"\n' > board.dts
    cc -E -P -nostdinc -undef -D__DTS__ -x assembler-with-cpp -I ${boardDts}/include \
      -I ${boardDts}/arch/arm64/boot/dts/qcom -I ${src}/dt board.dts -o board.pre
    mkdir -p $out
    dtc -I dts -O dtb -q -o $out/board.dtb board.pre
  '';

  # pdfb's board side, the LED tool and the clean-room Adreno checks, built with the PureDarwin SDK
  tools = pkgs.runCommand "puredarwin-msm8916-uz801-tools-arm64" {
    # pdfb and the adreno tools are MIT, led.c MPL-2.0 OR BSD-2-Clause
    meta.license = with lib.licenses; [ mit mpl20 bsd2 ];
  } ''
    mkdir -p $out/usr/sbin $out/usr/bin
    cc() { ${cc} -isysroot ${sdk} -O2 -Wall "$@"; }
    cd ${src}/tools
    cc -o $out/usr/sbin/pdfbd pdfbd.c -framework IOKit -framework CoreFoundation -Wno-unused-function
    cc -o $out/usr/sbin/vfbtest vfbtest.c -framework IOKit -framework CoreFoundation
    cc -o $out/usr/sbin/pdfbsend pdfbsend.c -Wno-unused-function
    cc -o $out/usr/sbin/detach detach.c
    cc -o $out/usr/bin/led led.c -framework IOKit -framework CoreFoundation
    cc -o $out/usr/sbin/pdgldemo pdgldemo.c -I${p.mesa-msm-arm64}/usr/include \
      -L${p.mesa-msm-arm64}/usr/lib -lEGL -lGLESv2
    cc -o $out/usr/sbin/msmparams msmparams.c
    cc -o $out/usr/sbin/msmsubmit msmsubmit.c
  '';

  # what makes a root this stick's: pdfbd started by launchd, neuswc's settings, the GPU and WCNSS firmware
  config = pkgs.runCommand "puredarwin-msm8916-uz801-config-arm64" {
    # the plist and env file are PureDarwin's, the firmware Qualcomm's (a300: LICENSE.qcom, WCNSS: the stick's own)
    meta.license = with lib.licenses; [ mpl20 bsd2 ];
    passthru.unfreeLicense = lib.licenses.unfreeRedistributableFirmware;
  } ''
    install -Dm644 ${src}/config/org.puredarwin.pdfbd.plist $out/System/Library/LaunchDaemons/org.puredarwin.pdfbd.plist
    install -Dm644 ${src}/config/neuswc.env $out/etc/neuswc.env
    install -Dm644 ${a300Pm4} $out/Library/Firmware/qcom/a300_pm4.fw
    install -Dm644 ${a300Pfp} $out/Library/Firmware/qcom/a300_pfp.fw
    for f in ${wcnssFirmware}/*; do install -Dm644 $f $out/Library/Firmware/qcom/$(basename $f); done
    install -Dm644 ${wcnssFirmware}/WCNSS_qcom_wlan_nv.bin $out/Library/Firmware/wlan/prima/WCNSS_qcom_wlan_nv.bin
  '';

  prune = [
    "System/Library/Kernels" "include" "usr/include" "usr/local/include" "pd-guest-headers"
    "pd-xpc-dev" "lib/pkgconfig" "usr/lib/pkgconfig" "applets.txt" "System/Library/Frameworks/Kernel.framework"
    "System/Library/Extensions" "usr/share/man"
    # daemons for hardware this port does not drive
    "System/Library/LaunchDaemons/com.apple.mDNSResponder.plist"
    "System/Library/LaunchDaemons/org.puredarwin.dbus.plist"
    "System/Library/LaunchDaemons/org.puredarwin.wifi-autojoin.plist"
    "System/Library/LaunchDaemons/org.puredarwin.pdpowerd.plist"
    "System/Library/LaunchDaemons/org.puredarwin.pdkext.plist"
  ];

  # the RAM root: shell, adb, pdfbd and wifi (configd names en0, wifiutil joins), gzipped into the boot image's
  # ramdisk slot (lk2nd allows 64 MB) and inflated by xnu-loader
  ramRoot = p.ramdisk-arm64-sun50i.override {
    kc = p.kc-arm64-msm8916;
    # about 130 MB is used, the whole image stays in the stick's ram
    ramdiskMB = 160;
    extraPackages = configdPackages ++ [ p.pdadbd-arm64 p.ioreg-arm64 tools config ];
    ramdiskPrune = prune;
  };

  # pdroot (disk0s15 on OpenStick's GPT): the same plus the Argon desktop on freedreno
  pdroot = p.ramdisk-arm64-sun50i.override {
    kc = p.kc-arm64-msm8916;
    ramdiskMB = 1000;
    extraPackages = configdPackages ++ [ p.pdadbd-arm64 p.ioreg-arm64 p.pdgltri-msm-arm64
      p.argon-msm-arm64 p.argon-desktop-msm-arm64 tools config ];
    ramdiskPrune = prune ++ [ "System/Library/Frameworks/System.framework/Versions/B/PrivateHeaders"
      "usr/lib/libiconv.a" "usr/lib/libcharset.a" "usr/lib/system/libsystem_kernel.a"
      "usr/lib/system/libsystem_platform.a" ];
  };
  pdrootImg = pkgs.runCommand "puredarwin-msm8916-uz801-pdroot" { nativeBuildInputs = [ pkgs.e2fsprogs pkgs.android-tools ]; } ''
    mkdir -p $out
    cp ${pdroot}/ramdisk.img $out/pdroot.img
    chmod u+w $out/pdroot.img
    tune2fs -L pdroot -U 5d1c0e2a-8f3b-4c6d-9e7a-0b1c2d3e4f50 $out/pdroot.img >/dev/null
    e2fsck -fy $out/pdroot.img >/dev/null || [ $? -le 1 ]
    # sparse, so fastboot can send it to a stock stick's userdata in pieces
    img2simg $out/pdroot.img $out/pdroot-sparse.img
  '';

  # root is md0 for the RAM root, pdroot (disk0s15) on an OpenStick-partitioned stick, userdata (disk0s28) on a
  # stock one, where the eMMC write fence opens at userdata's first block
  bootArgsFor = rd: "-v debug=0x2000a keepsyms=1 serial=3 wfi=0 -nogzalloc_mode no_interrupt_masked_debug=1 "
    + "rd=${rd} use_contiguous_hint=0 pdmsm=1 pdvfb=6400480 pdwcnss=1"
    + lib.optionalString (rd == "disk0s28") " pdemmcwritefrom=3014656";

  # an Android boot.img v0 for lk2nd: xnu-loader carrying the collection and boot-args, gzipped with the DTB
  # appended, and the ramdisk (if any) as ramdisk.img.gz in the ramdisk cpio
  bootImg = name: rd: ramdisk: let
    initrd = pkgs.runCommand "puredarwin-msm8916-uz801-initrd.cpio" { nativeBuildInputs = [ pkgs.cpio ]; } ''
      mkdir -p EFI/BOOT
      cp ${p.kc-arm64-msm8916}/kernel EFI/BOOT/kernel
      printf '%s' ${lib.escapeShellArg (bootArgsFor rd)} > EFI/BOOT/boot-args.txt
      find EFI | sort | cpio -o -H newc --quiet --reproducible > $out
    '';
    loader = xnu-loader.packages.${system}.kernel-arm64-msm8916.override { embeddedInitrd = initrd; };
  in pkgs.runCommand "puredarwin-${name}" { nativeBuildInputs = [ pkgs.android-tools pkgs.cpio ]; } ''
    mkdir -p $out
    gzip -9 -n -c ${loader}/boot/xnu-loader.Image | cat - ${dtb}/board.dtb > Image.gz-dtb
    ${if ramdisk == null then "rdarg=" else ''
      gzip -9 -n -c ${ramdisk} > ramdisk.img.gz
      echo ramdisk.img.gz | cpio -o -H newc --quiet > rd.cpio
      rdarg="--ramdisk rd.cpio"
    ''}
    mkbootimg --kernel Image.gz-dtb $rdarg --base 0x80000000 --kernel_offset 0x80000 \
      --ramdisk_offset 0x2000000 --tags_offset 0x1e00000 --second_offset 0xf00000 \
      --pagesize 2048 --cmdline "" -o $out/boot.img
  '';

  # TF-A BL31 for msm8916 with the WCNSS PAS service (pronto_scm_log.c), started where sbl1 loads hyp
  bl31 = pkgs.runCommand "puredarwin-tfa-bl31-msm8916" {
    nativeBuildInputs = [ pkgs.pkgsCross.aarch64-embedded.buildPackages.gcc pkgs.gnumake pkgs.dtc pkgs.python3 ];
  } ''
    cp -r ${tfa} src && chmod -R u+w src && cd src
    cp ${src}/firmware/pronto_scm_log.c plat/qti/bear/msm8916/pronto_scm_log.c
    python3 - <<'PY'
    from pathlib import Path
    root = Path('plat/qti/bear/msm8916')
    setup = root / 'msm8916_setup.c'
    anchor = "\tMAP_REGION_FLAT(APCS_BASE, APCS_SIZE,\n\t\t\tMT_DEVICE | MT_RW | MT_SECURE | MT_EXECUTE_NEVER),"
    extra = "\n\tMAP_REGION_FLAT(0x0a21b000, 0x3000,\n\t\t\tMT_DEVICE | MT_RW | MT_SECURE | MT_EXECUTE_NEVER),"
    data = setup.read_text()
    if data.count(anchor) != 1:
        raise SystemExit('unexpected TF-A memory map')
    setup.write_text(data.replace(anchor, anchor + extra))
    # the PMU window and the firmware page need two more L3 tables than upstream's 4, and a release build
    # drops the bounds assert, so a fifth table overwrote PSCI's coherent data
    pdef = root / 'include' / 'platform_def.h'
    pd = pdef.read_text()
    if pd.count('#define MAX_XLAT_TABLES\t\t\t4') != 1:
        raise SystemExit('unexpected TF-A xlat table count')
    pdef.write_text(pd.replace('#define MAX_XLAT_TABLES\t\t\t4', '#define MAX_XLAT_TABLES\t\t\t6'))
    platform = root / 'platform.mk'
    platform.write_text(platform.read_text() + '\nBL31_SOURCES += plat/qti/bear/msm8916/pronto_scm_log.c\n')
    PY
    make -j$NIX_BUILD_CORES CROSS_COMPILE=aarch64-none-elf- OD=aarch64-none-elf-objdump OC=aarch64-none-elf-objcopy \
      PLAT=msm8916 PRELOADED_BL33_BASE=0x86400000 bl31 >build.log 2>&1 || { tail -20 build.log; exit 1; }
    install -Dm644 build/msm8916/release/bl31/bl31.elf $out/bl31.elf
    aarch64-none-elf-objcopy -O binary build/msm8916/release/bl31/bl31.elf $out/bl31.bin
  '';

  # the stock stick's tz and hyp: tzswitch carrying BL31, and lkshim, both test-signed for stock sbl1.
  # edlOnReset makes TF-A's PSCI reset land in EDL, for probes that must not boot on
  firmware = edlOnReset: pkgs.runCommand "puredarwin-msm8916-uz801${lib.optionalString edlOnReset "-edl"}-firmware" {
    nativeBuildInputs = [ pkgs.gcc-arm-embedded pkgs.pkgsCross.aarch64-embedded.buildPackages.binutils
      (pkgs.python3.withPackages (ps: [ ps.cryptography ])) ];
  } ''
    mkdir -p $out
    cp ${src}/firmware/tzswitch.S ${src}/firmware/tzswitch.ld . && cp ${bl31}/bl31.bin .
    arm-none-eabi-as -march=armv8-a ${lib.optionalString edlOnReset "--defsym EDL_ON_RESET=1"} tzswitch.S -o tzswitch.o
    arm-none-eabi-ld -T tzswitch.ld -z max-page-size=4096 tzswitch.o -o tzswitch.elf
    aarch64-none-elf-as ${src}/firmware/lkshim.S -o lkshim.o
    aarch64-none-elf-ld -T ${src}/firmware/lkshim.ld -z max-page-size=4096 lkshim.o -o lkshim.elf
    python3 ${qtestsign}/qtestsign.py tz tzswitch.elf -o $out/tz.mbn >/dev/null
    python3 ${qtestsign}/qtestsign.py hyp lkshim.elf -o $out/hyp.mbn >/dev/null
    cp ${bl31}/bl31.bin $out/
  '';

  # lk2nd as stock aboot RAM-boots it: a QCDT holding every stock board id, all on lk2nd's one DTB
  lk2ndStock = pkgs.runCommand "puredarwin-lk2nd-msm8916-stock-firmware" {
    nativeBuildInputs = [ pkgs.gcc-arm-embedded pkgs.gnumake pkgs.dtc pkgs.python3 ];
  } ''
    cp -r ${lk2nd} src && chmod -R u+w src && cd src
    patchShebangs lk2nd/scripts scripts
    export LD_LIBRARY_PATH=${pkgs.dtc}/lib
    make -j$NIX_BUILD_CORES TOOLCHAIN_PREFIX=arm-none-eabi- lk2nd-msm8916 >build.log 2>&1 || { tail -20 build.log; exit 1; }
    mkdir -p $out
    python3 ${src}/lk2nd/mkstockqcdt.py ${src}/lk2nd/stock-qcdt-ids.txt build-lk2nd-msm8916/lk2nd.img $out/lk2nd.img
  '';

  bootRam = bootImg "bootimg-msm8916-uz801-ram" "md0" "${ramRoot}/ramdisk.img";

  # RAM-boots the stick from lk2nd fastboot (nothing is written to flash) and attaches to the console
  runner = pkgs.writeShellScriptBin "puredarwin-msm8916-uz801" ''
    set -eu
    fb=${pkgs.android-tools}/bin/fastboot
    img=''${1:-${bootRam}/boot.img}
    product=$($fb getvar product 2>&1 | sed -n 's/^product: //p')
    case "$product" in
      lk2nd-*) ;;
      MSM8916|"")
        [ -n "$product" ] || { echo "no fastboot device" >&2; exit 1; }
        echo "stock aboot fastboot: RAM-booting lk2nd first"
        $fb boot ${lk2ndStock}/lk2nd.img
        for i in $(seq 1 20); do sleep 1; $fb getvar product 2>&1 | grep -q lk2nd && break; done ;;
      *) echo "unexpected fastboot product '$product'" >&2; exit 1 ;;
    esac
    $fb boot "$img"
    echo "waiting for the PureDarwin console (1209:0001, /dev/ttyACM0)"
    for i in $(seq 1 90); do [ -e /dev/ttyACM0 ] && break; sleep 1; done
    [ -e /dev/ttyACM0 ] || { echo "no /dev/ttyACM0 after 90 s" >&2; exit 1; }
    [ -t 0 ] && exec ${pkgs.picocom}/bin/picocom -b 115200 /dev/ttyACM0
    echo /dev/ttyACM0
  '';

  view = pkgs.stdenv.mkDerivation {
    pname = "pdfbview";
    version = "0.1";
    src = "${src}/tools";
    nativeBuildInputs = [ pkgs.pkg-config ];
    buildInputs = [ pkgs.libx11 pkgs.libxext pkgs.libusb1 ];
    buildPhase = ''
      $CC -O2 -Wall -o pdfbview pdfbview.c $(pkg-config --cflags --libs x11 xext libusb-1.0)
    '';
    installPhase = "install -Dm755 pdfbview $out/bin/pdfbview";
  };
in
{
  # images
  bootimg-msm8916-uz801-ram = bootRam;
  bootimg-msm8916-uz801 = bootImg "bootimg-msm8916-uz801" "disk0s15" null;
  bootimg-msm8916-uz801-stock = bootImg "bootimg-msm8916-uz801-stock" "disk0s28" null;
  ramdisk-arm64-msm8916-uz801 = ramRoot;
  image-msm8916-uz801-pdroot = pdrootImg;
  # firmware
  msm8916-uz801-firmware = firmware false;
  msm8916-uz801-edl-firmware = firmware true;
  tfa-bl31-msm8916-firmware = bl31;
  lk2nd-msm8916-stock-firmware = lk2ndStock;
  # runner, packages
  msm8916-uz801-runner = runner;
  dtb-msm8916-uz801 = dtb;
  msm8916-uz801-tools-arm64 = tools;
  msm8916-uz801-config-arm64 = config;
  pdfbview = view;
}
