# chromebook-sc7180.nix - a ChromeOS kernel partition that RAM-boots the SC7180 kernel on the trogdor
# "wormdingler" board (Lenovo IdeaPad Duet 3). It goes on a USB stick, which the firmware starts in
# developer mode with "Boot from external disk" (Ctrl+U). The internal disk is not written. The board's
# disk images carry one as partition 3, and a new kernel can be written over it alone:
#
#   dd if=puredarwin-sc7180-wormdingler-usb.kpart of=/dev/sdX3 bs=1M conv=fsync
#
# depthcharge loads a FIT from the partition: xnu-loader as the arm64 Linux Image (carrying the kernel
# collection, boot-args and an ext4 ramdisk in its embedded cpio) and the wormdingler device trees, of
# which it picks the one whose compatible names the board. No UART is reachable without a debug cable,
# so the console is xnu-loader's DRAM log in the firmware's ramoops region, which survives the warm
# reset back into the internal system. A hang ends in that reset by the APSS watchdog.
#
# Given rootUUID, the partition carries no ramdisk: the kernel mounts the root filesystem with that UUID
# from the same stick instead, as an image built with the same rootUUID lays it out (image-arm64-sc7180-wormdingler).
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
{ lib, pkgs, kc, arm64CrossToolchain, xnu-loader
, rootUUID ? null
# boot-args after the common ones, the root's and the GPU's
, extraBootArgs ? "pdmsm=1 pdmsmtest=1"
, name ? "puredarwin-sc7180-wormdingler"
}:
let
  # the firmware's ramoops region (/reserved-memory/ramoops, 1 MiB): its first half holds two oops
  # records Linux only rewrites the 12-byte headers of, where the log's 8 copies sit
  ramlog = "0xffec7000";
  # the APSS watchdog, its bark on SPI 0
  wdt = "0x17c10000";
  wdtBark = "32";

  rootArg = if rootUUID == null then "rd=md0" else "boot-uuid=${lib.toUpper rootUUID}";
  bootArgs = "-v debug=0x2000a keepsyms=1 serial=3 -nogzalloc_mode no_interrupt_masked_debug=1 ${rootArg} ${extraBootArgs}";

  # the GPU microcode, from linux-firmware (LICENSE.qcom, redistributable)
  linuxFirmware = name: hash: pkgs.fetchurl {
    url = "https://gitlab.com/kernel-firmware/linux-firmware/-/raw/20241210/${name}";
    inherit hash;
  };
  sqe = linuxFirmware "qcom/a630_sqe.fw" "sha256-HCG1J9kYNIfMVQ2ruz9D5VXfWpd6Rhk0/GHwY1qaqQw=";
  gmu = linuxFirmware "qcom/a630_gmu.bin" "sha256-2o2bGx9cGgsxHzJWcJO0go88gAMd2ENfkawTxmThc6Y=";
in rec {
  # the microcode where the GPU driver looks for it, for the ramdisk and for a full root
  firmware = pkgs.runCommand "puredarwin-sc7180-gpu-firmware" { } ''
    mkdir -p $out/Library/Firmware/qcom
    cp ${sqe} $out/Library/Firmware/qcom/a630_sqe.fw
    cp ${gmu} $out/Library/Firmware/qcom/a630_gmu.bin
  '';

  # a full root's boot check, run by launchd when pdduetcheck=1 is set (chromebook-sc7180/duetcheck.sh)
  checkJob = pkgs.runCommand "puredarwin-sc7180-duetcheck" { } ''
    install -Dm755 ${./chromebook-sc7180/duetcheck.sh} $out/usr/local/libexec/duetcheck.sh
    install -Dm644 ${./chromebook-sc7180/org.puredarwin.duetcheck.plist} \
      $out/System/Library/LaunchDaemons/org.puredarwin.duetcheck.plist
  '';

  # the ramdisk's /sbin/launchd: opens the GPU's render node, prints what it reports, then reboots
  init = pkgs.runCommand "puredarwin-sc7180-gpuinit" { } ''
    mkdir -p $out/sbin
    ${arm64CrossToolchain}/bin/arm64-apple-darwin20.4-clang -target arm64-apple-darwin20.4 -O2 -ffreestanding \
      -fno-stack-protector -fno-builtin -nostdlib -static -Wl,-e,__start -o $out/sbin/launchd ${./chromebook-sc7180/gpuinit.c}
  '';

  ramdisk = pkgs.runCommand "puredarwin-sc7180-ramdisk" {
    nativeBuildInputs = [ pkgs.e2fsprogs pkgs.fakeroot pkgs.gzip ];
  } ''
    mkdir -p root/sbin root/dev root/tmp root/etc root/private/var/empty
    cp ${init}/sbin/launchd root/sbin/launchd
    chmod 755 root/sbin/launchd
    cp -r ${firmware}/Library root/Library
    chmod -R u+w root/Library
    fakeroot bash -c 'chown -R 0:0 root && mke2fs -q -F -t ext4 -b 4096 -O ^orphan_file -L darwin-ramdisk -d root ramdisk.img 2048'
    mkdir -p $out
    gzip -9n < ramdisk.img > $out/ramdisk.img.gz
  '';

  initrd = pkgs.runCommand "puredarwin-sc7180-initrd" { nativeBuildInputs = [ pkgs.cpio ]; } ''
    mkdir -p root/EFI/BOOT $out
    cp ${kc}/kernel root/EFI/BOOT/kernel
    printf '%s' ${lib.escapeShellArg bootArgs} > root/EFI/BOOT/boot-args.txt
    ${lib.optionalString (rootUUID == null) "cp ${ramdisk}/ramdisk.img.gz root/ramdisk.img.gz"}
    (cd root && find . -mindepth 1 | sed 's|^\./||' | sort | cpio -o -H newc --reproducible --quiet) > $out/initrd.cpio
  '';

  loader = pkgs.pkgsCross.aarch64-multiplatform.callPackage "${xnu-loader}/kernel/arm64.nix" {
    platform = "generic";
    inherit ramlog;
    hangWdt = wdt;
    hangWdtBark = wdtBark;
    embeddedInitrd = "${initrd}/initrd.cpio";
  };

  # the upstream wormdingler trees (rev1 with the BOE or INX panel, either codec), built from the
  # devicetree-rebasing mirror and never kept in the tree
  dtbs = pkgs.runCommand "puredarwin-dtb-sc7180-wormdingler" {
    src = pkgs.fetchgit {
      url = "https://git.kernel.org/pub/scm/linux/kernel/git/devicetree/devicetree-rebasing.git";
      rev = "765d590c63386d13351a62d919326b99841cdc7d";
      sparseCheckout = [ "src/arm64/qcom" "src/arm" "include" ];
      hash = "sha256-lW7P+CykC7ZpTwgt0kCg/maXRPyRrNxvtJ/F/yeTiyQ=";
    };
    nativeBuildInputs = [ pkgs.dtc pkgs.stdenv.cc ];
  } ''
    mkdir -p $out
    cd $src
    for b in rev1-boe rev1-boe-rt5682s rev1-inx rev1-inx-rt5682s; do
      cpp -nostdinc -undef -x assembler-with-cpp -D__DTS__ -I include -I src/arm64/qcom -I src/arm64 -I src \
        src/arm64/qcom/sc7180-trogdor-wormdingler-$b.dts > $TMPDIR/$b.dts
      dtc -q -I dts -O dtb -o $out/sc7180-trogdor-wormdingler-$b.dtb $TMPDIR/$b.dts
      # iokit reads an interrupt specifier's first cell as the GIC INTID, so the GPU's
      # <GIC_SPI 300 IRQ_TYPE_LEVEL_HIGH> starts with its INTID, 32 + 300, instead. Left as it is, a
      # specifier names INTID 0, an SGI: the USB controller's, <GIC_SPI 133 ...>, put its handler there,
      # and none of its interrupts arrived
      fdtput -t i $out/sc7180-trogdor-wormdingler-$b.dtb /soc@0/gpu@5000000 interrupts 332 0 4
      fdtput -t i $out/sc7180-trogdor-wormdingler-$b.dtb /soc@0/usb@a6f8800/usb@a600000 interrupts 165 0 4
      fdtput -t i $out/sc7180-trogdor-wormdingler-$b.dtb /soc@0/geniqup@8c0000/i2c@890000 interrupts 637 0 4
    done
  '';

  # depthcharge's FIT: the lz4 Image as kernel_noload, one configuration per device tree
  fit = pkgs.runCommand "puredarwin-sc7180-fit" { nativeBuildInputs = [ pkgs.ubootTools pkgs.dtc pkgs.lz4 ]; } ''
    lz4 -12 -q ${loader}/boot/xnu-loader.Image Image.lz4
    {
      echo '/dts-v1/;'
      echo '/ { description = "PureDarwin"; #address-cells = <1>; images {'
      echo 'kernel { data = /incbin/("Image.lz4"); type = "kernel_noload"; arch = "arm64"; os = "linux";'
      echo '  compression = "lz4"; load = <0>; entry = <0>; };'
      n=1
      for d in ${dtbs}/*.dtb; do
        echo "fdt-$n { description = \"$(basename $d)\"; data = /incbin/(\"$d\"); type = \"flat_dt\";"
        echo "  arch = \"arm64\"; compression = \"none\"; hash { algo = \"sha1\"; }; };"
        n=$((n+1))
      done
      echo '}; configurations { default = "conf-1";'
      for i in $(seq 1 $((n-1))); do echo "conf-$i { kernel = \"kernel\"; fdt = \"fdt-$i\"; };"; done
      echo '}; };'
    } > image.its
    mkdir -p $out
    mkimage -D "-I dts -O dtb -p 2048" -f image.its $out/image.fit >/dev/null
  '';

  # the kernel partition, signed with the developer keys a board in developer mode accepts
  kpart = pkgs.runCommand "${name}-kpart" { nativeBuildInputs = [ pkgs.vboot_reference ]; } ''
    echo "puredarwin" > cmdline
    dd if=/dev/zero of=bootloader.bin bs=512 count=1 status=none
    keys=${pkgs.vboot_reference}/share/vboot/devkeys
    mkdir -p $out
    vbutil_kernel --pack $out/${name}.kpart --version 1 --vmlinuz ${fit}/image.fit --arch arm64 \
      --keyblock $keys/kernel.keyblock --signprivate $keys/kernel_data_key.vbprivk \
      --config cmdline --bootloader bootloader.bin
    size=$(stat -c %s $out/${name}.kpart)
    echo "kpart: $size bytes"
    if [ $size -gt 33554432 ]; then echo "kpart is larger than 32 MiB" >&2; exit 1; fi
  '';
}
