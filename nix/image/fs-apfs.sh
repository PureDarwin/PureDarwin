# fs-apfs.sh - the root as an APFS container
# shellcheck shell=bash

# mkapfs makes an empty container, libapfsrw fills it. No root or mount
# needed, so this works in the sandbox, fakeroot preserves uid/gid.
truncate -s $((root_size * 512)) root.img
mkapfs -L PDROOT root.img
fakeroot bash <<FAKESCRIPT
chown -R 0:0 "$staging"
. "$PD_OWNERSHIP"
set_ownership "$staging"
apfsrw populate root.img "$staging"
FAKESCRIPT
# the boot volume has to be the System role, mkapfs leaves it None and nothing matches boot-uuid
apfsrw role root.img system
apfsrw ls root.img >/dev/null
dd if=root.img of=$img bs=512 seek=$root_start count=$root_size conv=notrunc,sparse status=none
