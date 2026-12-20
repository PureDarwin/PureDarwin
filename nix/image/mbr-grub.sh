# mbr-grub.sh - GRUB's BIOS boot code in the MBR and the gap before the ESP
# shellcheck shell=bash

le() { # value bytes -> little-endian binary on stdout
  local v=$1 n=$2 i
  for ((i = 0; i < n; i++)); do printf "\\x$(printf %02x $(( (v >> (8 * i)) & 0xff )))"; done
}
core_lba=34
core_sectors=$((($(stat -c %s "$PD_GRUB_MULTIBOOT/core.img") + 511) / 512))
test $((core_lba + core_sectors)) -le 2048
cp "$PD_GRUB_MULTIBOOT/boot.img" grub-boot.img
cp "$PD_GRUB_MULTIBOOT/core.img" grub-core.img
chmod u+w grub-boot.img grub-core.img
# What grub-bios-setup would write: boot.img's kernel sector, and
# diskboot's blocklist for the rest of core.img
le $core_lba 8 | dd of=grub-boot.img bs=1 seek=$((0x5c)) conv=notrunc status=none
le $((core_lba + 1)) 8 | dd of=grub-core.img bs=1 seek=$((0x1f4)) conv=notrunc status=none
le $((core_sectors - 1)) 2 | dd of=grub-core.img bs=1 seek=$((0x1fc)) conv=notrunc status=none
# Keep the protective MBR's partition table and signature (bytes 440-511)
dd if=grub-boot.img of=$img bs=1 count=440 conv=notrunc status=none
dd if=grub-core.img of=$img bs=512 seek=$core_lba conv=notrunc status=none
