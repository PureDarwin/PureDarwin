# esp-grub.sh - GRUB's config and the xnu-loader it starts, on the ESP
# shellcheck shell=bash

if [ -n "$PD_GRUB_MULTIBOOT" ]; then grub_loader=$PD_GRUB_MULTIBOOT; else grub_loader=$PD_GRUB_EFI; fi
{
  cat <<'GRUBCFG'
serial --unit=0 --speed=115200
terminal_input console serial
terminal_output console serial
set timeout=2
GRUBCFG
  if [ "$PD_GRUB_PROTOCOL" = linux ]; then
    cat <<'GRUBCFG'
menuentry "PureDarwin" {
  set gfxpayload=1024x768x32,auto
  linux /boot/xnu-loader.bzImage
  initrd /boot/initrd.cpio
  boot
}
GRUBCFG
  else
    cat <<'GRUBCFG'
menuentry "PureDarwin" {
  multiboot2 /boot/xnu-loader.elf
  module2 /EFI/BOOT/kernel /EFI/BOOT/kernel
  module2 /EFI/BOOT/boot-args.txt /EFI/BOOT/boot-args.txt
  boot
}
GRUBCFG
  fi
} > grub.cfg
mmd -D s -i esp.img ::/boot ::/boot/grub 2>/dev/null || true
mcopy -o -i esp.img grub.cfg                               ::/boot/grub/grub.cfg
if [ "$PD_GRUB_PROTOCOL" = linux ]; then
  mkdir -p initrd-root/EFI/BOOT
  cp "$PD_KC/kernel" initrd-root/EFI/BOOT/kernel
  cp boot-args.txt initrd-root/EFI/BOOT/boot-args.txt
  (cd initrd-root && find EFI | sort | cpio -o -H newc --reproducible --quiet) > initrd.cpio
  mcopy -o -i esp.img "$grub_loader/xnu-loader.bzImage"       ::/boot/xnu-loader.bzImage
  mcopy -o -i esp.img initrd.cpio                            ::/boot/initrd.cpio
else
  mcopy -o -i esp.img "$grub_loader/xnu-loader.elf"           ::/boot/xnu-loader.elf
fi
if [ -n "$PD_GRUB_EFI" ]; then
  mcopy -o -i esp.img "$PD_GRUB_EFI/grubx64.efi"                 ::/EFI/BOOT/BOOTX64.EFI
fi
