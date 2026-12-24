# gpt.sh - the disk image and its GPT: the ESP, then the root partition sized to what gets staged
# shellcheck shell=bash

LINUX_FS_GUID=0FC63DAF-8483-4772-8E79-3D69D8477DE4
APFS_GUID=7C3457EF-0000-11AA-AA11-00306543ECAC
# Apple_HFS, the type xnu-loader derives boot-uuid from (devtree.c read_hfs_uuid_from_blockio),
# AppleFileSystemDriver then publishes boot-uuid-media for the matching volume
HFS_GUID=48465300-0000-11AA-AA11-00306543ECAC

img=puredarwin.img
# espMB is a floor too: pd-update keeps up to four sets of boot files on a store image's ESP while it writes a fifth
esp_mb=$PD_ESP_MB
if [ -n "$PD_SPARE_GENERATION" ] && [ -n "$PD_XNU_LOADER" ]; then
  esp_need=$(($(du -s -m -c -L "$PD_KC/kernel" "$PD_XNU_LOADER/img" | tail -1 | cut -f1) * 6))
  [ "$esp_mb" -ge "$esp_need" ] || esp_mb=$esp_need
fi
esp_sectors=$((esp_mb * 2048))
# rootMB is a floor, the partition grows to the tree that gets staged (the system tree, or for a
# store image the closure, twice when the next generation needs room beside it) plus a quarter and 64 MiB,
# and to an inode per 16 KiB (mke2fs's ratio) for every path in it
root_mb=$PD_ROOT_MB
root_src=("$PD_SYSTEM_TREE")
if [ -n "$PD_NIX_STORE" ]; then
  mapfile -t root_src < "$PD_SYSTEM_CLOSURE/store-paths"
fi
staged_mb=$(du -s -m -c "${root_src[@]}" | tail -1 | cut -f1)
staged_paths=$(find "${root_src[@]}" | wc -l)
if [ -n "$PD_SPARE_GENERATION" ]; then
  staged_mb=$((staged_mb * 2))
  staged_paths=$((staged_paths * 2))
fi
need_mb=$((staged_mb + staged_mb / 4 + 64))
inode_mb=$((staged_paths * 16 / 1024 + 64))
[ "$need_mb" -lt "$inode_mb" ] && need_mb=$inode_mb
if [ "$need_mb" -gt "$root_mb" ]; then
  echo "root partition: $root_mb MiB is too small for $staged_mb MiB in $staged_paths paths, using $need_mb MiB"
  root_mb=$need_mb
fi
root_sectors=$((root_mb * 2048))

# the fixed uuid goes on the ext4 root only, xnu-loader reads boot-uuid from the others' volumes
root_uuid=()
case $PD_ROOT_FS_TYPE in
  apfs) root_guid=$APFS_GUID root_label="Darwin APFS Root" ;;
  hfs) root_guid=$HFS_GUID root_label="Darwin HFS Root" ;;
  *)
    root_guid=$LINUX_FS_GUID root_label="Darwin ext4 Root"
    [ -z "$PD_ROOT_UUID" ] || root_uuid=(-u "2:$PD_ROOT_UUID")
    ;;
esac
img_sectors=$((2048 + esp_sectors + root_sectors + 2048))
truncate -s $((img_sectors * 512)) $img
sgdisk \
  -n 1:2048:+${esp_mb}M -t 1:EF00 -c 1:"EFI System Partition" \
  -n 2:0:+${root_mb}M -t 2:$root_guid -c 2:"$root_label" "${root_uuid[@]}" \
  $img >/dev/null

read -r root_start root_size <<<"$(sfdisk -d $img | grep -i type=$root_guid \
  | sed -E 's/.*start= *([0-9]+), *size= *([0-9]+),.*/\1 \2/')"
read -r esp_start esp_size <<<"$(sfdisk -d $img | grep -i type=C12A7328 \
  | sed -E 's/.*start= *([0-9]+), *size= *([0-9]+),.*/\1 \2/')"
