#!/bin/sh
# names.sh E4H WORK [SEED] - programs working on the same names, each everyday pattern on a fresh image
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Fails if a file was damaged, lost or got two names, or if e2fsck -fn finds anything.
# names.c does the same from user space in a running system, dirs.c wedged the file system lock
e=$1 w=$2 bad=0
mkdir -p "$w"
for l in lock save rotate unlink tree meta append; do
	i=$w/$l.img; rm -rf "$i" "$i.log"; truncate -s 64M "$i"; mke2fs -q -F -t ext4 -b 4096 -O ^orphan_file "$i"
	load=names; [ $l = append ] && load=append
	out=$(E4H_SEED=${3:-1} E4H_NAMES=$l E4H_LOAD=$load E4H_NORECORD=1 timeout 120 "$e" run "$i" "$i.log" 4 800 0 0 1 2>/dev/null) || { echo "$l: the load failed"; bad=1; continue; }
	n=$(echo "$out" | awk '/damaged|gone|lost|two names/ { n += $NF } END { print n + 0 }')
	if e2fsck -fn "$i.log/final.img" > "$w/$l.fsck" 2>&1 && python3 -I "$(dirname "$0")/reach.py" "$i.log/final.img" >> "$w/$l.fsck" 2>&1 && [ "$n" = 0 ]; then echo "$l: ok"; else echo "$l: $n files or records damaged or lost, see $w/$l.fsck"; bad=1; fi
	rm -rf "$i" "$i.log"
done
exit $bad
