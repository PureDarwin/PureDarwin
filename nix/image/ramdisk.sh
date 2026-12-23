# ramdisk.sh - the RAM root the loader hands XNU as md0, from the staged tree
# shellcheck shell=bash

# Build the netboot-style RAMDisk from the same minimal staging tree used
# for the normal root image. The loader reads this file from the ESP and
# publishes it as /chosen/memory-map/RAMDisk for XNU's md0 device.
#
# ext4, not FAT: a Darwin root filesystem is full of symlinks (all of
# /usr/lib) and depends on execute bits, neither of which FAT records, the
# mcopy loop could only skip them. Same mke2fs invocation as the root image
# (fs-ext4.sh), including the fakeroot chown, because uid 0 ownership matters just
# as much here.
# PD_RAMDISK_PRUNE is space-separated paths under the root
for prune in $PD_RAMDISK_PRUNE; do
  if [ -e "$staging/$prune" ]; then
    echo "ramdisk: pruning $prune ($(du -sh "$staging/$prune" | cut -f1))"
    rm -rf "$staging/$prune"
  fi
done
ramdisk_img="$PWD/ramdisk.img"
# the size is a count of -b sized blocks, so MB * 1024*1024/4096
fakeroot bash <<FAKESCRIPT
chown -R 0:0 "$staging"
. "$PD_OWNERSHIP"
set_ownership "$staging"
mke2fs -q -F -t ext4 \
  -b 4096 \
  -O ^orphan_file \
  -L darwin-ramdisk \
  -d "$staging" \
  "$ramdisk_img" $(( PD_RAMDISK_MB * 256 )) >/dev/null
FAKESCRIPT
cat > ramdisk-debugfs.cmds <<'EOF'
set_inode_field /private/var/empty mode 040755
EOF
if [ -n "$PD_AUX_LOAD" ]; then
  # with SIP on the kernel maps only an aux KC carrying SF_RESTRICTED, ext4 keeps it in trusted.bsdflags
  printf '\000\000\010\000' > restricted.bin
  echo "ea_set -f restricted.bin /Library/KernelCollections/AuxiliaryKernelExtensions.kc trusted.bsdflags" >> ramdisk-debugfs.cmds
fi
debugfs -w -f ramdisk-debugfs.cmds "$ramdisk_img" >/dev/null

if [ -z "$PD_NETBOOT_ONLY" ]; then
  mcopy -o -i esp.img "$ramdisk_img" ::/ramdisk.img
fi
