#!/bin/sh
# check1.sh E4H LOGDIR BASE - one crash image BASE.img: replayed by the kext and by debugfs, both must
# fsck clean and hold every file whose fsync returned before the crash. Prints one result line.
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
e4h=$1 log=$2 b=$3
res=ok why=
cp --sparse=always "$b.img" "$b.k.img"
# E4H_MOUNTERR="E4H_FAILWRITE=3": first a mount that meets that I/O error, the next one has to put it right
[ -z "$E4H_MOUNTERR" ] || env E4H_EARLY=1 $E4H_MOUNTERR "$e4h" replay "$b.k.img" > "$b.k0.log" 2>&1
if ! "$e4h" replay "$b.k.img" > "$b.k.log" 2>&1; then res=FAIL why="$why kext-replay"; fi
if ! e2fsck -fn "$b.k.img" > "$b.k.fsck" 2>&1; then res=FAIL why="$why fsck-after-kext-replay"; fi
# replay only: e2fsck -fy -E journal_only would go on to repair, hiding what the replay left
debugfs -w -n -R journal_run "$b.img" > /dev/null 2>&1
# files that were removed while open are on the orphan list, which e2fsck -n does not empty. The preen run may do that
# and nothing else
if dumpe2fs -h "$b.img" 2>/dev/null | grep -q '^First orphan inode'; then
	e2fsck -fp "$b.img" > "$b.e.preen" 2>&1 || true
	if grep -vE 'Clearing orphaned inode|could be (narrower|shorter)|^[^:]*: [0-9]+/[0-9]+ files|^$' "$b.e.preen" | grep -q .; then res=FAIL why="$why orphans-after-debugfs-replay"; fi
fi
if ! e2fsck -fn "$b.img" > "$b.e.fsck" 2>&1; then res=FAIL why="$why fsck-after-debugfs-replay"; fi
# directories cut off the tree in a circle, which e2fsck does not see
if ! python3 -I "$(dirname "$0")/reach.py" "$b.k.img" "$b.img" > "$b.reach" 2>&1; then res=FAIL why="$why unreachable-inodes"; fi
# the model load: the tree must be the one after some operation since the last sync
if [ -s "$log/hist" ]; then
	n=$(sed -n 's/^# point \([0-9]*\).*/\1/p' "$b.mk")
	for img in "$b.img" "$b.k.img"; do
		cp --sparse=always "$img" "$b.v.img"
		"$e4h" verify "$b.v.img" "$log" "$n" "${E4H_WRITERS:-1}" > "$b.v.log" 2>&1 || { res=FAIL why="$why model@$(basename $img)"; cat "$b.v.log" >> "$b.model"; }
		rm -f "$b.v.img"
	done
fi
for img in "$b.img" "$b.k.img"; do
	# a replaced link names one of its targets at any time
	for path in $(sed -n 's/^#@ //p' "$b.mk"); do
		debugfs -R "cat $path" "$img" 2>/dev/null | tr '\0' 0 | grep -Eqx '/nix/store/[0-9]{32}-puredarwin-system-0.1' ||
			{ res=FAIL why="$why bad-link:$path@$(basename $img)"; }
	done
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
echo "$res $(basename $b) $(grep '^# ' $b.mk | cut -c3-)$why"
# failures move out of the generator's way, it only counts images still waiting for a checker. A bad kext fails
# hundreds of times, so only the first few keep their images
f="$(dirname "$b")/../fail"
if [ $res = ok ]; then rm -f "$b".*; else
	mkdir -p "$f"
	[ "$(ls "$f" | grep -c '\.k\.img$')" -lt 4 ] || rm -f "$b".img "$b".k.img
	mv "$b".* "$f/"
fi
