#!/bin/sh
# check1.sh E4H LOGDIR BASE - one crash image BASE.img: replayed by the kext and by debugfs, both must
# fsck clean and hold every file whose fsync returned before the crash. Prints one result line.
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
e4h=$1 log=$2 b=$3
res=ok why=
cp --sparse=always "$b.img" "$b.k.img"
if ! "$e4h" replay "$b.k.img" > "$b.k.log" 2>&1; then res=FAIL why="$why kext-replay"; fi
if ! e2fsck -fn "$b.k.img" > "$b.k.fsck" 2>&1; then res=FAIL why="$why fsck-after-kext-replay"; fi
# replay only: e2fsck -fy -E journal_only would go on to repair, hiding what the replay left
debugfs -w -n -R journal_run "$b.img" > /dev/null 2>&1
if ! e2fsck -fn "$b.img" > "$b.e.fsck" 2>&1; then res=FAIL why="$why fsck-after-debugfs-replay"; fi
for img in "$b.img" "$b.k.img"; do
	: > "$b.cmds"
	while read -r idx path; do
		case $idx in \#*) continue ;; esac
		echo "dump $path $b.d.${idx%[-~]}" >> "$b.cmds"
	done < "$b.mk"
	debugfs -f "$b.cmds" "$img" > /dev/null 2>&1
	while read -r idx path; do
		case $idx in \#*) continue ;; esac
		how=${idx##*[0-9]} idx=${idx%[-~]}
		# a file on its way out is gone or intact, a replaced one is intact or has another size
		case $how in
		-) [ -e "$b.d.$idx" ] || continue ;;
		\~) [ "$(stat -c %s "$b.d.$idx" 2>/dev/null)" = "$(stat -c %s "$log/exp/$idx")" ] || { rm -f "$b.d.$idx"; continue; } ;;
		esac
		if ! cmp -s "$b.d.$idx" "$log/exp/$idx"; then res=FAIL why="$why ${how:+back-with-wrong-}lost:$path@$(basename $img)"; fi
		rm -f "$b.d.$idx"
	done < "$b.mk"
done
echo "$res $(basename $b) $(grep '^#' $b.mk | cut -c3-)$why"
# failures move out of the generator's way, it only counts images still waiting for a checker. A bad kext fails
# hundreds of times, so only the first few keep their images
f="$(dirname "$b")/../fail"
if [ $res = ok ]; then rm -f "$b".*; else
	mkdir -p "$f"
	[ "$(ls "$f" | grep -c '\.k\.img$')" -lt 4 ] || rm -f "$b".img "$b".k.img
	mv "$b".* "$f/"
fi
