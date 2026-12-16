# msm8917-j2y18lte.nix - Samsung Galaxy J2 Pro 2018 (SM-J250, MSM8917): boot image and Argon root for lk2nd
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# Same chain as the UZ801 (nix/msm8916-uz801.nix): lk2nd on the stock aboot, then xnu-loader as an arm64 Image with the
# kernel collection and boot-args in its embedded cpio. The root is an ext4 image written to the phone's userdata
# partition, so the boot image carries no ramdisk. The board tree is Linux 6.14's msm8917-xiaomi-riva.dts (GPL), read
# from the kernel.org tarball at build time and never kept in this tree
{ pkgs, lib, system, xnu-loader, p, shellPackages }:

let
  src = ../src/Boards/msm8917-j2y18lte;
  linuxSrc = pkgs.fetchurl {
    url = "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.14.tar.xz";
    hash = "sha256-opS2g+exYbsFF7sy7H7R0up2A9+6utE1Fw7RLQDEdnA=";
  };

  # the board tree is Linux's own qcom/msm8917-xiaomi-riva.dts (GPL-2.0), read from the tarball above and compiled here,
  # never kept in this tree. The phone has no tree of its own in Linux, so the few things that differ are set with
  # fdtput on the compiled blob: the model, a root level simple-framebuffer (the loader reads only that one, and lk2nd
  # fills it in) in place of riva's in /chosen, and no qcom,board-id, which is riva's and would not match this phone
  dtb = pkgs.runCommand "puredarwin-dtb-msm8917-j2y18lte" { nativeBuildInputs = [ pkgs.xz pkgs.dtc pkgs.stdenv.cc ]; } ''
    mkdir linux
    tar -xf ${linuxSrc} --strip-components=1 -C linux --wildcards "*/include/dt-bindings" \
      "*/include/uapi/linux/input-event-codes.h" "*/arch/arm64/boot/dts/qcom/*" "*/scripts/dtc/include-prefixes"
    cd linux
    cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp -I arch/arm64/boot/dts/qcom \
      -I scripts/dtc/include-prefixes -I include arch/arm64/boot/dts/qcom/msm8917-xiaomi-riva.dts -o ../board.pre
    cd ..
    mkdir -p $out
    dtc -I dts -O dtb -q -o $out/board.dtb board.pre
    fdtput -t s $out/board.dtb / model "Samsung Galaxy J2 Pro 2018 (SM-J250)"
    fdtput -t s $out/board.dtb / compatible samsung,j2y18lte qcom,msm8917
    fdtput -d $out/board.dtb / qcom,board-id
    fdtput -r $out/board.dtb /chosen/framebuffer@90001000
    fdtput -c $out/board.dtb /framebuffer@90001000
    fdtput -t s $out/board.dtb /framebuffer@90001000 compatible simple-framebuffer
    fdtput -t x $out/board.dtb /framebuffer@90001000 reg 0x0 0x90001000 0x0 $(printf '0x%x' $((540 * 960 * 3)))
    fdtput -t i $out/board.dtb /framebuffer@90001000 width 540
    fdtput -t i $out/board.dtb /framebuffer@90001000 height 960
    fdtput -t i $out/board.dtb /framebuffer@90001000 stride $((540 * 3))
    fdtput -t s $out/board.dtb /framebuffer@90001000 format r8g8b8
  '';

  # the root is userdata, GPT entry 48 (disk0s48). pdemmcwritefrom opens PDQcomSDHCI's write fence at userdata's
  # first block (8036352 in Samsung's PIT), so nothing below it, the bootloaders, modem and efs, can be written.
  # serial_video_mirror makes the video console the active one
  bootArgs = "-v debug=0x2000a keepsyms=1 serial=3 wfi=0 -nogzalloc_mode no_interrupt_masked_debug=1 "
    + "use_contiguous_hint=0 cpus=1 serial_video_mirror=1 rd=disk0s48 pdemmcwritefrom=8036352";

  bootimg = let
    initrd = pkgs.runCommand "puredarwin-j2y18lte-initrd.cpio" { nativeBuildInputs = [ pkgs.cpio ]; } ''
      mkdir -p EFI/BOOT
      cp ${p.kc-arm64-j2y18lte}/kernel EFI/BOOT/kernel
      printf "%s" ${lib.escapeShellArg bootArgs} > EFI/BOOT/boot-args.txt
      find EFI | sort | cpio -o -H newc --quiet --reproducible > $out
    '';
    loader = xnu-loader.packages.${system}.kernel-arm64-msm8916.override {
      # the RAM log has to sit where this phone's bootloader chain leaves DRAM alone across a warm reset
      # (0xa8001000 and up is wiped on the way back to lk2nd), where it can be read with lk2nd's `oem debug`
      embeddedInitrd = initrd; ramlog = "0xa9000000"; stageBars = false;
    };
  in pkgs.runCommand "puredarwin-bootimg-msm8917-j2y18lte" { nativeBuildInputs = [ pkgs.android-tools ]; } ''
    mkdir -p $out
    gzip -9 -n -c ${loader}/boot/xnu-loader.Image | cat - ${dtb}/board.dtb > Image.gz-dtb
    # lk2nd puts the ramdisk where it likes (0x83600000 on msm8952), the offsets are the kernel's and the tags'
    mkbootimg --kernel Image.gz-dtb --base 0x80000000 --kernel_offset 0x80000 \
      --tags_offset 0x1e00000 --second_offset 0xf00000 \
      --pagesize 2048 --cmdline "lk2nd.pass-simplefb=autorefresh,xrgb8888" -o $out/boot.img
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
    "usr/lib/libiconv.a" "usr/lib/libcharset.a" "usr/lib/system/libsystem_kernel.a" "usr/lib/system/libsystem_platform.a"
    "System/Library/Frameworks/System.framework/Versions/B/PrivateHeaders"
    "usr/share/zsh" "usr/share/licenses" "System/Library/Frameworks/DriverKit.framework"
  ];

  # neuswc's settings, and what the msm mesa build needs where its install names say it is: libGL and the others
  # name themselves /usr/lib/lib*.dylib, libgallium links /lib/libdrm.2.dylib and /usr/lib/libLLVM.dylib and the wayland
  # libraries /lib/libwayland-*.dylib, while the packages put them in /usr/lib/pd-msm-mesa and /usr/lib
  config = pkgs.runCommand "puredarwin-j2y18lte-config-arm64" { } ''
    install -Dm644 ${src}/config/neuswc.env $out/etc/neuswc.env
    mkdir -p $out/usr/lib $out/lib
    cp -L ${p.llvm-arm64}/usr/lib/libLLVM.dylib $out/usr/lib/libLLVM.dylib
    cp -L ${p.libdrm-dri-arm64}/lib/libdrm.2.dylib $out/lib/libdrm.2.dylib
    chmod 755 $out/usr/lib/libLLVM.dylib $out/lib/libdrm.2.dylib
    for f in ${p.mesa-msm-arm64}/usr/lib/libGL.1.dylib ${p.mesa-msm-arm64}/usr/lib/libEGL.1.dylib \
             ${p.mesa-msm-arm64}/usr/lib/libGLESv2.2.dylib ${p.mesa-msm-arm64}/usr/lib/libgallium-*.dylib; do
      ln -s pd-msm-mesa/$(basename $f) $out/usr/lib/$(basename $f)
    done
    for l in libwayland-client.0 libwayland-server.0 libwayland-cursor.0 libwayland-egl.1; do
      ln -s ../usr/lib/$l.dylib $out/lib/$l.dylib
    done
  '';

  # the Argon desktop with software compositing: zsh, the msm neuswc bundle and the desktop apps
  argonRoot = p.ramdisk-arm64-sun50i.override {
    kc = p.kc-arm64-j2y18lte;
    ramdiskMB = 1400;
    extraPackages = shellPackages ++ [ p.ioreg-arm64 p.argon-msm-arm64 p.argon-desktop-msm-arm64 config ];
    ramdiskPrune = prune;
  };
  userdataImg = pkgs.runCommand "puredarwin-msm8917-j2y18lte-userdata" { nativeBuildInputs = [ pkgs.e2fsprogs pkgs.android-tools ]; } ''
    mkdir -p $out
    cp ${argonRoot}/ramdisk.img $out/userdata.img
    chmod u+w $out/userdata.img
    tune2fs -L pdroot -U 5d1c0e2a-8f3b-4c6d-9e7a-0b1c2d3e4f50 $out/userdata.img >/dev/null
    e2fsck -fy $out/userdata.img >/dev/null || [ $? -le 1 ]
    # sparse, so fastboot can send it to the phone's userdata in pieces
    img2simg $out/userdata.img $out/userdata-sparse.img
  '';
in
{
  image-msm8917-j2y18lte-userdata = userdataImg;
  bootimg-msm8917-j2y18lte = bootimg;
  # for inspecting the tree the loader hands XNU
  dtb-msm8917-j2y18lte = dtb;
}
