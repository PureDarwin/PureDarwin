# fs-ext4.sh - the root as ext4, and the same tree as a tarball when the image wants one
# shellcheck shell=bash

truncate -s $((root_size * 512)) root.img
# mke2fs -d records each source file's uid/gid, and under Nix the whole
# staging tree is owned by the unprivileged build user (uid 1000/gid 100),
# not root. That breaks anything that checks for root ownership. This fixes that issue.
fakeroot bash <<FAKESCRIPT
chown -R 0:0 "$staging"
. "$PD_OWNERSHIP"
set_ownership "$staging"
mke2fs -q -F -t ext4 \
  -b 4096 \
  -O ^orphan_file \
  -L darwin-ext4 ${PD_ROOT_UUID:+-U $PD_ROOT_UUID} \
  -d "$staging" \
  root.img >/dev/null
if [ -n "$PD_ROOTFS_TARBALL" ]; then
  tar --numeric-owner --sort=name --mtime=@1 -C "$staging" -czf rootfs.tar.gz .
fi
FAKESCRIPT
# /private/var/empty must be 0755 (mke2fs -d may have staged it u+rwX-only).
cat > root-debugfs.cmds <<'EOF'
set_inode_field /private/var/empty mode 040755
EOF
if [ -n "$PD_AUX_LOAD" ]; then
  printf '\000\000\010\000' > restricted.bin
  echo "ea_set -f restricted.bin /Library/KernelCollections/AuxiliaryKernelExtensions.kc trusted.bsdflags" >> root-debugfs.cmds
fi
debugfs -w -f root-debugfs.cmds root.img >/dev/null

dd if=root.img of=$img bs=512 seek=$root_start count=$root_size conv=notrunc,sparse status=none
