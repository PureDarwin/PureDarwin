# gpt-chromeos.sh - a ChromeOS kernel partition after the root, for firmware that starts its kernel from one
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# shellcheck shell=bash

# room for a larger kernel to be written over the one the image carries
kpart_mb=64
kpart_size=$(stat -c %s "$PD_CHROMEOS_KERNEL")
if [ "$kpart_size" -gt $((kpart_mb * 1048576)) ]; then
  echo "$PD_CHROMEOS_KERNEL: $kpart_size bytes do not fit the $kpart_mb MiB kernel partition" >&2
  exit 1
fi
truncate -s "+${kpart_mb}M" $img
# the attributes are priority 10 (bits 48-51) and successful (bit 56), with no tries left to count down:
# the firmware may start it any number of times
sgdisk -e $img >/dev/null
sgdisk \
  -n 3:0:+${kpart_mb}M -t 3:FE3A2A5D-4F32-41A7-B725-ACCC3285A309 -c 3:"Darwin Kernel" \
  -A 3:set:49 -A 3:set:51 -A 3:set:56 \
  $img >/dev/null
kpart_start=$(sgdisk -i 3 $img | sed -n 's/^First sector: \([0-9]*\).*/\1/p')
dd if="$PD_CHROMEOS_KERNEL" of=$img bs=512 seek="$kpart_start" conv=notrunc status=none
