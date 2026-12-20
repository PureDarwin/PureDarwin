# esp.sh - the EFI system partition: the loaders, the kernel collection, boot-args and the board's files
# shellcheck shell=bash

truncate -s $((esp_size * 512)) esp.img
mkfs.vfat -F 32 -n EFI esp.img >/dev/null
mmd -i esp.img ::/EFI ::/EFI/BOOT
if [ -n "$PD_XNU_LOADER" ]; then
  mcopy -o -i esp.img "$PD_XNU_LOADER/img/EFI/BOOT/$PD_EFI_BINARY" "::/EFI/BOOT/$PD_EFI_BINARY"
fi
# PD_EXTRA_LOADERS is loader:EFIBINARY pairs
for extra in $PD_EXTRA_LOADERS; do
  loader=${extra%:*} binary=${extra##*:}
  mcopy -o -i esp.img "$loader/img/EFI/BOOT/$binary" "::/EFI/BOOT/$binary"
done
mcopy -o -i esp.img "$PD_KC/kernel"                          ::/EFI/BOOT/kernel
mcopy -o -i esp.img boot-args.txt                          ::/EFI/BOOT/boot-args.txt
if [ -n "$PD_BOARD_DTB" ]; then
  # the device tree and its licence texts and source note
  mcopy -o -i esp.img "$PD_BOARD_DTB/board.dtb"                 ::/EFI/BOOT/board.dtb
  mmd -i esp.img ::/EFI/BOOT/board-dtb
  mcopy -s -o -i esp.img "$PD_BOARD_DTB/SOURCE" "$PD_BOARD_DTB/licenses" ::/EFI/BOOT/board-dtb/
fi
if [ -n "$PD_ESP_FIRMWARE" ]; then
  mmd -i esp.img ::/EFI/BOOT/firmware
  for firmware in $PD_ESP_FIRMWARE; do
    mcopy -o -i esp.img "$firmware" "::/EFI/BOOT/firmware/$(basename "$firmware")"
  done
fi
if [ -n "$PD_LEGACY_BOOT" ]; then
  # a stable 8.3 alias, the minimal FAT reader does not parse LFNs
  mcopy -o -i esp.img boot-args.txt                          ::/EFI/BOOT/BOOTARGS.TXT
fi
