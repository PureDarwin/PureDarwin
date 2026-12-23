#!/bin/sh
# below.sh E4H WORK - directories moved below themselves, then a move below a wrong .. on a damaged disk
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
e=$1 w=$2 bad=0
mkdir -p "$w"
for l in good loop file freed none; do
	i=$w/$l.img; rm -rf "$i" "$i.log"; truncate -s 64M "$i"; mke2fs -q -F -t ext4 -b 4096 -O ^orphan_file "$i"
	# what .. of /odd is on the damaged disks. The freed directory keeps its old block with a good .. in it, and
	# 40 other free inodes come before it, so the load does not get its number for a new directory
	case $l in
	good) to= ;;
	loop) to="ln /odd/in .." ;;
	file) to="ln /file .." ;;
	freed) to="ln /gone .." ;;
	none) to="ls" ;;
	esac
	if [ -n "$to" ]; then
		{ printf 'mkdir /odd\nmkdir /odd/in\n'; seq -f 'mkdir /t%g' 40
		printf 'mkdir /gone\nwrite /dev/null file\ncd /odd\nunlink ..\n%s\ncd /\n' "$to"
		if [ $l = freed ]; then echo "rmdir /gone"; seq -f 'rmdir /t%g' 40; fi; } | debugfs -w -f - "$i" > "$w/$l.debugfs" 2>&1
	fi
	if E4H_LOAD=below E4H_NORECORD=1 timeout 60 "$e" run "$i" "$i.log" 1 400 0 0 1 > "$w/$l.out" 2>&1; then echo "$l: ok $(grep -E 'BELOW|nothing can move' "$w/$l.out" | tr '\n' ' ')"; else echo "$l: $(grep fatal "$w/$l.out")"; bad=1; rm -rf "$i" "$i.log"; continue; fi
	[ $l != good ] || { e2fsck -fn "$i.log/final.img" && python3 -I "$(dirname "$0")/reach.py" "$i.log/final.img"; } > "$w/$l.fsck" 2>&1 || { echo "$l: e2fsck finds errors, see $w/$l.fsck"; bad=1; }
	rm -rf "$i" "$i.log"
done
exit $bad
