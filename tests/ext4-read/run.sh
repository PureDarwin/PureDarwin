#!/bin/sh
# run.sh WORK EXT4TOOL - copies ext4 images out with ext4tool and diffs them against what the kernel mounts
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# needs Linux, e2fsprogs, GNU diff/find, and sudo -n for loop mounts
w=$1 tool=$2
[ -n "$w" ] && [ -x "$tool" ] || { echo "usage: run.sh WORK EXT4TOOL"; exit 2; }
fail=0
# explicit loop devices, mount -o loop reuses a still-attached one and then refuses ro
mnt() { # mnt IMG [ro]
	dev=$(sudo -n losetup -f --show "$1") || return 1
	sudo -n mount ${2:+-o ro} "$dev" mnt || { sudo -n losetup -d "$dev"; return 1; }
}
umnt() {
	sudo -n umount mnt; sudo -n losetup -d "$dev"
}
mkdir -p "$w" && cd "$w" || exit 2
sudo -n mkdir -p mnt
src=$w/src
# the reference tree, built once on the host
if [ ! -d "$src" ]; then
	mkdir -p "$src/a/b/c/d" "$src/log" "$src/htree" "$src/modes"
	head -c 25000000 /dev/urandom > "$src/big.bin"
	echo deep > "$src/a/b/c/d/leaf.txt"
	head -c 70000 /dev/urandom > "$src/a/b/mid.bin"
	echo tiny > "$src/a/tiny"
	: > "$src/empty"
	i=0; while [ $i -lt 5000 ]; do echo "entry $i" > "$src/htree/file-with-a-longish-name-$i"; i=$((i + 1)); done
	ln -s a/b/c/d/leaf.txt "$src/rel-link"
	ln -s /private/var/log/system.log "$src/abs-link"
	ln -s does/not/exist "$src/dangling"
	ln -s a/b/c/d/../../../../a/b/c/d/../../../../a/b/c/d/../../../../a/b/c/d/leaf.txt "$src/long-link"
	ln -s ../a "$src/log/up"
	echo secret > "$src/modes/m0600"; chmod 0600 "$src/modes/m0600"
	echo run > "$src/modes/m0751"; chmod 0751 "$src/modes/m0751"
	mkdir "$src/modes/d0700"; chmod 0700 "$src/modes/d0700"
	awk 'BEGIN { for (i = 0; i < 20000; i++) printf "Dec 19 12:00:%02d pd kernel: line %d\n", i % 60, i }' > "$src/log/system.log"
	touch -d '2024-03-04 05:06:07' "$src/a/tiny"
fi

# cmpt TRUTH OUT: content, symlink targets, modes and mtimes must match
cmpt() {
	sudo -n diff -r --no-dereference "$1" "$2" > diff.out 2>&1 || { echo "  content differs:"; head -20 diff.out; return 1; }
	(cd "$1" && sudo -n find . ! -type l -printf '%p %m %Ts\n' | sort) > t.lst
	(cd "$2" && find . ! -type l -printf '%p %m %Ts\n' | sort) > o.lst
	diff t.lst o.lst > lst.diff || { echo "  mode/mtime differs:"; head -20 lst.diff; return 1; }
	echo "  identical: $(grep -c . t.lst) files and dirs, $(cd "$2" && find . -type l | wc -l) symlinks, $(du -sk "$2" | cut -f1) KiB"
}

# populate MNT: fragment the free space first so big.bin ends up in many extents
populate() {
	sudo -n sh -c '
		m=$1 s=$2
		mkdir "$m/filler"; i=0
		while head -c 32768 /dev/zero > "$m/filler/f$i" 2>/dev/null; do i=$((i + 1)); done
		sync; i=0; while [ -e "$m/filler/f$i" ]; do rm -f "$m/filler/f$i"; i=$((i + 2)); done; sync
		cp "$s/big.bin" "$m/big.bin"; sync
		rm -rf "$m/filler"
		cp -a "$s/a" "$s/log" "$s/htree" "$s/modes" "$s/empty" "$s/rel-link" "$s/abs-link" "$s/dangling" "$s/long-link" "$m/"
		# a sparse file and one with preallocated, unwritten space
		truncate -s 9000000 "$m/sparse.bin"; echo middle | dd of="$m/sparse.bin" bs=1 seek=4000000 conv=notrunc 2>/dev/null
		fallocate -l 3000000 "$m/prealloc.bin"; echo head | dd of="$m/prealloc.bin" conv=notrunc 2>/dev/null
		touch -r "$s/big.bin" "$m/big.bin"
		sync' sh "$1" "$src"
}

clean_case() {
	name=$1; shift
	echo "== clean $name ($*)"
	rm -f "$name.img"; truncate -s 160M "$name.img"
	mkfs.ext4 -q -F "$@" "$name.img" >/dev/null 2>&1 || mke2fs -q -F "$@" "$name.img" || { echo "  mkfs failed"; fail=1; return; }
	mnt "$name.img" || { fail=1; return; }
	populate mnt
	umnt
	mnt "$name.img" ro
	sum0=$(sha256sum < "$name.img")
	rm -rf out; mkdir out
	"$tool" stat "$name.img" /big.bin | grep -E 'flags|extent_depth' | tr '\n' ' '; echo
	echo "  extents of big.bin: $(debugfs -R 'ex /big.bin' "$name.img" 2>/dev/null | grep -c '^ *[0-9]/')"
	if "$tool" cp -R "$name.img" / out/root 2> err.out; then
		cmpt mnt out/root || fail=1
	else
		echo "  ext4tool failed:"; cat err.out; fail=1
	fi
	"$tool" cat "$name.img" /a/b/../b/c/d/leaf.txt | cmp - "$src/a/b/c/d/leaf.txt" || { echo "  cat with .. failed"; fail=1; }
	"$tool" cat "$name.img" /log/up/b/mid.bin | cmp - "$src/a/b/mid.bin" || { echo "  cat through symlink failed"; fail=1; }
	"$tool" cp "$name.img" /big.bin out && cmp out/big.bin "$src/big.bin" || { echo "  cp single file failed"; fail=1; }
	[ "$(sha256sum < "$name.img")" = "$sum0" ] || { echo "  IMAGE CHANGED"; fail=1; }
	umnt
}

journal_case() {
	name=$1; shift
	echo "== journal $name ($*)"
	rm -f "$name.img" "$name.snap" "$name.kern"; truncate -s 160M "$name.img"
	mkfs.ext4 -q -F -J size=32 "$@" "$name.img" >/dev/null 2>&1 || mke2fs -q -F -J size=32 "$@" "$name.img" || { fail=1; return; }
	mnt "$name.img" || { fail=1; return; }
	sudo -n mount -o remount,commit=1 mnt
	# no global sync here, it would write the committed metadata in place and leave the journal moot.
	# fsync commits a transaction and leaves checkpointing for later, like a machine that hangs
	sudo -n sh -c '
		m=$1 s=$2
		cp -a "$s/a" "$s/log" "$m/"; sync "$m/log/system.log" "$m/a/b/mid.bin"
		mkdir -p "$m/j/d"; i=0; while [ $i -lt 400 ]; do echo $i > "$m/j/d/n$i"; i=$((i + 1)); done; sync "$m/j/d"
		# freed metadata blocks get revoke records, reusing them as data catches a replay that ignores revokes
		rm -rf "$m/j/d"; sync "$m/j"
		head -c 6000000 /dev/urandom > "$m/j/reuse.bin"; sync "$m/j/reuse.bin"
		cat "$s/log/system.log" >> "$m/log/system.log"; echo "the last line before the power cut" >> "$m/log/system.log"
		sync "$m/log/system.log"
		mkdir "$m/j/newdir"; echo fresh > "$m/j/newdir/f"; ln -s newdir/f "$m/j/newlink"
		cp -a "$s/htree" "$m/j/"; sync "$m/j/newdir/f" "$m/j/htree"
		sleep 3' sh mnt "$src"
	# the backing file now holds a crashed fs, committed metadata only in the journal
	cp "$name.img" "$name.snap"
	umnt
	echo "  features: $(dumpe2fs -h "$name.snap" 2>/dev/null | grep -o 'needs_recovery')"
	echo "  journal: $(debugfs -R 'logdump' "$name.snap" 2>/dev/null | grep -c 'Found expected sequence') descriptor blocks, $(debugfs -R 'logdump' "$name.snap" 2>/dev/null | grep -c 'revoke table') revoke blocks"
	echo "  without replay (debugfs) /j has: $(debugfs -R 'ls /j' "$name.snap" 2>/dev/null | tr -s ' \n' ' ' | cut -c1-120)"
	sum0=$(sha256sum < "$name.snap")
	cp "$name.snap" "$name.kern"
	mnt "$name.kern" && sudo -n mount -o remount,ro mnt || { fail=1; return; }
	rm -rf out; mkdir out
	if "$tool" cp -R "$name.snap" / out/root 2> err.out; then
		sed 's/^/  /' err.out
		cmpt mnt out/root || fail=1
		tail -1 out/root/log/system.log | sed 's/^/  last log line: /'
	else
		echo "  ext4tool failed:"; cat err.out; fail=1
	fi
	[ "$(sha256sum < "$name.snap")" = "$sum0" ] || { echo "  IMAGE CHANGED"; fail=1; }
	umnt
	rm -f "$name.kern"
}

# a tiny fs forces the freed dir blocks to be reused as file data, replaying them past their revoke corrupts the file
revoke_case() {
	name=$1; shift
	echo "== revoke $name ($*)"
	rm -f "$name.img" "$name.snap"; truncate -s 12M "$name.img"
	mke2fs -q -F -J size=2 "$@" "$name.img" || { fail=1; return; }
	mnt "$name.img" || { fail=1; return; }
	sudo -n mount -o remount,commit=1 mnt
	sudo -n sh -c 'm=$1; mkdir -p $m/d; i=0; while [ $i -lt 3000 ]; do : > $m/d/name-padding-padding-$i; i=$((i + 1)); done; sync $m/d
		rm -rf $m/d; sync $m
		head -c 20000000 /dev/urandom > $m/fill 2>/dev/null; sync $m/fill; sleep 3' sh mnt
	cp "$name.img" "$name.snap"
	umnt
	echo "  revoke blocks in the journal: $(debugfs -R logdump "$name.snap" 2>/dev/null | grep -c 'revoke table')"
	cp "$name.snap" "$name.kern"
	mnt "$name.kern" && sudo -n mount -o remount,ro mnt || { fail=1; return; }
	rm -rf out; mkdir out
	"$tool" cp -R "$name.snap" / out/root 2> err.out && cmpt mnt out/root || { cat err.out; fail=1; }
	umnt
	rm -f "$name.kern"
}

clean_case ext4-4k -t ext4
clean_case ext4-1k -t ext4 -b 1024
clean_case ext4-inline -t ext4 -O inline_data
clean_case ext4-nocsum32 -t ext4 -O ^metadata_csum,^64bit
clean_case ext4-metabg -t ext4 -O meta_bg,^resize_inode
clean_case ext3 -t ext3
journal_case j-4k -t ext4
journal_case j-1k -t ext4 -b 1024
journal_case j-nocsum64 -t ext4 -O ^metadata_csum
journal_case j-ext3 -t ext3
revoke_case r-ext3 -t ext3 -b 1024
revoke_case r-ext4 -t ext4 -b 1024
[ $fail = 0 ] && echo "ALL OK" || echo "FAILURES"
exit $fail
