# fs-hfs.sh - the root as HFS+, filled from a tar of the staged tree
# shellcheck shell=bash

truncate -s $((root_size * 512)) root.img

# HFS+ here is case-INSENSITIVE (hfsplus/libdmg only speak the
# case-insensitive catalog order), so fail loudly on any staged paths
# that would collide.
# A symlink whose name differs from its target only in case (Thunar ->
# thunar) is a compatibility alias for a name this filesystem already
# resolves, so it is redundant here rather than a conflict. Drop those
# before looking for collisions that actually cost content.
while IFS= read -r link; do
  target=$(readlink "$staging/$link")
  case "$target" in
    */*) continue ;;  # not a sibling alias, leave it for the check below
  esac
  if [ "$(basename "$link" | tr 'A-Z' 'a-z')" = "$(echo "$target" | tr 'A-Z' 'a-z')" ] &&
     [ "$(basename "$link")" != "$target" ]; then
    echo "dropping case-alias symlink ./$link -> $target (HFS+ resolves it already)"
    rm -f "$staging/$link"
  fi
done < <(cd "$staging" && find . -type l -printf '%P\n')

collisions=$( (cd "$staging" && find . | tr 'A-Z' 'a-z' | sort | uniq -d) || true)
if [ -n "$collisions" ]; then
  echo "error: case-colliding paths in staging tree (HFS+ is case-insensitive):" >&2
  echo "$collisions" >&2
  exit 1
fi

mkfs.hfsplus -v PureDarwin root.img >/dev/null

printf 'PDHFSRT1' | dd of=root.img bs=1 seek=$((1024 + 104)) conv=notrunc status=none
printf 'PDHFSRT1' | dd of=root.img bs=1 seek=$((root_size * 512 - 1024 + 104)) conv=notrunc status=none

tar --format=ustar --owner=0 --group=0 --hard-dereference \
  -cf staging.tar -C "$staging" .
if ! hfsplus root.img untar staging.tar > untar.log 2>&1; then
  echo "hfsplus untar failed; last lines:" >&2
  tail -40 untar.log >&2
  exit 1
fi

for path in /bin /usr/bin /usr/lib /etc; do
  hfsplus root.img ls "$path" >/dev/null
done
hfsplus root.img ls /usr/lib | grep -q libSystem.B.dylib
hfsplus root.img ls /bin | grep -q zsh

dd if=root.img of=$img bs=512 seek=$root_start count=$root_size conv=notrunc,sparse status=none
