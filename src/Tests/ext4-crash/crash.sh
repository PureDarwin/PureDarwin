#!/bin/sh
# crash.sh E4H WORK MKFS-OPTS WRITERS OPS POINTS TRIALS SEED [WDELAY_US FDELAY_US] - record one load, then check crash images
# E4H_LOAD=reuse deletes durable files while new ones take their blocks, links replaces links all the time, stale is
# the model load on a disk full of old data, which no file may show, fresh syncs nothing and no file may show zeroes. E4H_FULL=PCT
# fills the disk first, E4H_SIZE is its size and E4H_FAILCOMMIT=N makes the Nth commit block fail, more such errors are in
# host.c. With one of them the crash points lie around and after it. The loads split and churn (kpi.c) check
# themselves, for e4h run
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
set -e
here=$(cd "$(dirname "$0")" && pwd)
e4h=$1 w=$2 mk=$3
mkdir -p "$w"; rm -rf "$w/log" "$w/out" "$w/fail"
truncate -s 0 "$w/base.img"; truncate -s "${E4H_SIZE:-48M}" "$w/base.img"
mke2fs -q -F -t ext4 -b ${E4H_BS:-4096} -O ^orphan_file $mk "$w/base.img"
"$e4h" run "$w/base.img" "$w/log" "$4" "$5" "${9:-0}" "${10:-0}" 0 2>/dev/null
export E4H_WRITERS=$4
"$e4h" crash "$w/base.img" "$w/log" "$w/out" "$6" "$7" "$8" | xargs -P "${E4H_JOBS:-8}" -n 1 sh "$here/check1.sh" "$e4h" "$w/log" > "$w/results"
echo "trials $(wc -l < "$w/results") ok $(grep -c '^ok' "$w/results") fail $(grep -c '^FAIL' "$w/results" || true)"
