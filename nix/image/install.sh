# install.sh - the finished disk image into $out, or the netboot files when there is no disk
# shellcheck shell=bash

mkdir -p $out
if [ -n "$PD_NETBOOT_ONLY" ]; then
  cp "$PD_XNU_LOADER/img/EFI/BOOT/$PD_EFI_BINARY" "$out/$PD_EFI_BINARY"
  cp "$PD_KC/kernel" $out/kernel
  cp boot-args.txt $out/boot-args.txt
  cp ramdisk.img $out/ramdisk.img
  if [ -n "$PD_BOARD_DTB" ]; then
    cp "$PD_BOARD_DTB/board.dtb" $out/board.dtb
    mkdir -p $out/board-dtb
    cp -r "$PD_BOARD_DTB/SOURCE" "$PD_BOARD_DTB/licenses" $out/board-dtb/
  fi
else
  if [ "$PD_GPT_BLOCK_SIZE" = 4096 ]; then
    "$PD_PYTHON3" "$PD_GPT4K" puredarwin.img
  fi
  cp --sparse=always puredarwin.img "$out/$PD_IMAGE_FILE_NAME"
fi
if [ -n "$PD_ROOTFS_TARBALL" ]; then
  cp rootfs.tar.gz $out/rootfs.tar.gz
fi
