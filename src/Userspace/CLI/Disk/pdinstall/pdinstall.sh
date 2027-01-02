#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pdinstall: installs PureDarwin onto another disk, a system downloaded from the release stream or the one on the medium
# the app reads its stdout, one line each: "step <name>", "progress <0-100>", "run <command>", "error <text>", "done <text>"
# the loader goes on last and the root is called PDUnfinished until then, so a disk that did not get everything
# neither boots nor passes for an installed one

# the app starts this from the desktop session, whose PATH may not have the disk tools
PATH=/usr/sbin:/usr/bin:/sbin:/bin:$PATH
export PATH

LOG=/tmp/pdinstall.log
TARGET=/Volumes/PDInstall
ESP=/Volumes/PDInstallEFI
BOOTESP=/Volumes/PDBootEFI
STANDALONE=/usr/standalone/PureDarwin
SYSTEM=/run/current-system
BIOSTMP=/tmp/pdinstall.bios
WIFI=Library/Preferences/SystemConfiguration/org.puredarwin.wifi
ESPBYTES=$((300 * 1024 * 1024))

# the store path of the system being installed, empty for a medium without a store, and the bytes it takes
GEN=
BYTES=0
# what a failed install takes back: "erase", or the partitions it made
UNDO=
NEWLOADER=
MOUNTED=
CHILD=
FAILED=

say() { echo "$*"; echo "$*" >> "$LOG"; }

fail() {
	# taking things back can fail or be interrupted too
	[ -z "$FAILED" ] || exit 1
	FAILED=1
	trap '' INT TERM HUP PIPE
	say "error $*"
	[ -z "$CHILD" ] || { kill_tree "$CHILD"; wait "$CHILD" 2>/dev/null; }
	undo
	exit 1
}

# a process and all it started. A nix left behind would hold the target's filesystem
kill_tree() {
	for k in $(ps ax -o pid=,ppid= | awk -v p="$1" '$2 == p { print $1 }'); do kill_tree "$k"; done
	kill "$1" 2>/dev/null
}

# runs a command, logging it and its output
run() {
	say "run $*"
	"$@" >> "$LOG" 2>&1 || fail "$* exited with $?"
}

# after each write to the whole disk the kernel reads its table again, and until it has the disk is busy
when_free() {
	n=0
	while out=$("$@" 2>&1); rc=$?; [ "$rc" != 0 ]; do
		n=$((n + 1))
		case $out in *"Resource busy"*) [ "$n" -lt 20 ] || break ;; *) break ;; esac
		sleep 1
	done
	[ -z "$out" ] || printf '%s\n' "$out"
	return "$rc"
}

gpt_when_free() { when_free gpt "$@"; }

# a change to the partition table that has to work
table() {
	say "run gpt $*"
	gpt_when_free "$@" >> "$LOG" 2>&1 || fail "gpt $* failed: $(tail -n 1 "$LOG")"
}

# dd from or to the whole disk
disk_dd() {
	say "run dd $*"
	when_free dd "$@" >> "$LOG" 2>&1 || fail "dd $* failed: $(tail -n 1 "$LOG")"
}

mounted() { mount | grep -qF " on $1 ("; }

# unmount what was mounted here. The folder goes with the mount, an empty one in /Volumes is a disk on the desktop
release() {
	rc=0
	for m in "$BOOTESP" "$ESP" ${MOUNTED:+"$TARGET"}; do
		[ -d "$m" ] || continue
		n=0
		while mounted "$m"; do
			umount "$m" 2>> "$LOG" && break
			n=$((n + 1))
			[ "$n" -lt 10 ] || { rc=1; break; }
			sleep 1
		done
		rmdir "$m" 2>/dev/null
	done
	return $rc
}

undo() {
	# a loader next to another system's on an ESP that stays
	if [ -n "$NEWLOADER" ] && [ "$UNDO" != erase ]; then
		mounted "$ESP" || { mkdir -p "$ESP"; mount -t msdos "/dev/$NEWLOADER" "$ESP" >> "$LOG" 2>&1; }
		rm -rf "${ESP:?}/EFI/PureDarwin"
		sync
	fi
	release
	case $UNDO in
	'') ;;
	erase)
		if gpt_when_free destroy "$DISK" >> "$LOG" 2>&1; then say "run $DISK is left empty"
		else say "run $DISK could not be emptied, it holds an unfinished install that does not start"; fi ;;
	folder) say "run $TARGET holds a part of the system, the same command again goes on from there" ;;
	*)
		for i in $UNDO; do
			if gpt_when_free remove -i "$i" "$DISK" >> "$LOG" 2>&1; then say "run partition $i is removed again"
			else say "run partition $i holds an unfinished install and could not be removed"; fi
		done ;;
	esac
}

usage() {
	cat >&2 <<EOF
usage: pdinstall disks                      the disks and what is on them
       pdinstall systems                    what can be installed: "system <name> <bytes> <title>"
       pdinstall erase <disk> [options]     onto the whole disk, a new GPT with an EFI system partition
       pdinstall free <disk> [options]      into the largest free gap, beside what is already on the disk
       pdinstall folder <dir> [options]     into an ext4 partition you made and mounted, boot entry by hand
options: --system <name>   desktop, nvidia or minimal, downloaded, or medium, the system this runs from (default)
         --from <url>      another binary cache than the release stream's
         -y                do not ask
EOF
	exit 2
}

# the disk holding the running root filesystem, e.g. disk1
boot_disk() {
	# toybox stat: -c, and a device node's number comes as hex major and minor (bsd "stat -f" is not there)
	root=$(stat -c %d /)
	for n in /dev/disk*s*; do
		[ -b "$n" ] || continue
		set -- $(stat -c '%t %T' "$n")
		if [ $(( 0x$1 * 16777216 + 0x$2 )) = "$root" ]; then
			basename "$n" | sed 's/s[0-9]*$//'
			return
		fi
	done
	# a live system runs from a ramdisk, its medium is the disk whose EFI partition carries ramdisk.img
	probe=/Volumes/PDProbe
	mkdir -p "$probe"
	for n in /dev/disk*s*; do
		[ -b "$n" ] || continue
		mount -t msdos -o rdonly "$n" "$probe" 2>/dev/null || continue
		found=""
		[ -f "$probe/ramdisk.img" ] && found=1
		umount "$probe"
		if [ -n "$found" ]; then
			basename "$n" | sed 's/s[0-9]*$//'
			return
		fi
	done
}

# whole disks from the registry: name, size in bytes, removable
whole_disks() {
	# properties come in any order, so an entry is printed when the next one starts
	ioreg -r -c IOMedia -l | awk '
		function flush() { if (whole == "Yes" && name != "") print name, size, rem, wr; whole = name = size = rem = wr = "" }
		/\+-o / { flush() }
		/"Whole" = / { whole = $NF }
		/"Size" = / { size = $NF }
		/"Removable" = / { rem = $NF }
		/"Writable" = / { wr = $NF }
		/"BSD Name" = / { name = $NF; gsub(/"/, "", name) }
		END { flush() }
	'
}

# the free gaps of a disk in 512 byte blocks, largest first: start size
free_gaps() {
	gpt show "$1" 2>/dev/null | awk '$3 == "Unused" && $1 ~ /^[0-9]+$/ && $2 ~ /^[0-9]+$/ { print $1, $2 }' | sort -k2 -n -r
}

# partition indices whose type gpt names with the given text, e.g. "EFI System"
parts_of_type() {
	gpt show "$1" 2>/dev/null | awk -v t="$2" 'index($0, t) && $3 ~ /^[0-9]+$/ { print $3 }'
}

cmd_disks() {
	boot=$(boot_disk)
	whole_disks | while read -r name size rem wr; do
		flag=""
		[ "$name" = "$boot" ] && flag=" boot"
		[ "$rem" = "Yes" ] && flag="$flag removable"
		# a CD, or a stick written read-only, can only be the medium we started from
		[ "$wr" = "No" ] && flag="$flag readonly"
		echo "disk $name $size$flag"
		gpt show "$name" 2>/dev/null | awk -v d="$name" '$3 ~ /^[0-9]+$/ { $1 = $1; print "part " d "s" $3, $0 }'
		free_gaps "$name" | head -1 | awk -v d="$name" '{ print "free " d, $1, $2 * 512 }'
	done
}

# --- what gets installed

medium_bytes() { df -k / | awk 'NR == 2 { printf "%.0f\n", $3 * 1024 }'; }

# what went wrong in one short line: nix's last error, else what pd-update said about it. Of a long address only the
# server is shown, the log has it whole
last_error() {
	awk '{ sub(/\r$/, "") }
		/error: / { t = substr($0, index($0, "error: ") + 7); if (t != "") e = t }
		/^pd-update: / { sub(/^pd-update: */, ""); l = $0 }
		END { if (e == "") e = l; print e == "" ? "no reason given" : substr(e, 1, 300) }' |
		sed "s|'\\(https*://[^/']*\\)/[^']*'|\\1|g"
}

# "system <name> <bytes> <title>" per line, the medium first. Then "offline <reason>" when the stream can't be read
cmd_systems() {
	echo "system medium $(medium_bytes) The system on this drive"
	if list=$(pd-update systems 2>&1); then
		printf '%s\n' "$list" | awk '{ n = $1; b = $4; $1 = $2 = $3 = $4 = ""; sub(/^ +/, ""); print "system", n, b, $0 }'
	else
		echo "offline $(printf '%s\n' "$list" | last_error)"
	fi
}

# the system asked for is known to be there, signed, and how big it is, before any disk is touched
choose_system() {
	if [ "$SYS" = medium ]; then
		GEN=$(readlink "$SYSTEM" 2>/dev/null)
		BYTES=$(medium_bytes)
		return
	fi
	say "step Looking for the system"
	out=$(pd-update check ${FROM:+--from "$FROM"} "$SYS" 2>&1) || {
		printf '%s\n' "$out" >> "$LOG"
		fail "$SYS cannot be downloaded: $(printf '%s\n' "$out" | last_error)"
	}
	# shellcheck disable=SC2046
	set -- $(printf '%s\n' "$out" | tail -n 1)
	GEN=${1:-} BYTES=${2:-0}
	case $GEN in /nix/store/*) ;; *) fail "$SYS is no system" ;; esac
	case $BYTES in 0|*[!0-9]*) fail "the size of $SYS is not known" ;; esac
	say "run $GEN, $((BYTES / 1000000)) MB installed, $((${3:-0} / 1000000)) MB to download"
}

# room BYTES WHERE: the system, a quarter for the filesystem's own use and 64 MiB, as the images have it
room() {
	need=$((BYTES + BYTES / 4 + 64 * 1024 * 1024))
	[ "$1" -ge "$need" ] || fail "$2 has room for $(($1 / 1000000)) MB, the system needs $((need / 1000000)) MB"
	[ "$1" -ge $((need * 2)) ] || say "run note: $2 has no room for a second system beside this one, which an update needs"
}

# a path under the target, links at its end followed there and not here
inside() {
	p=$1
	while [ -L "$TARGET$p" ]; do
		l=$(readlink "$TARGET$p")
		case $l in /*) p=$l ;; *) p=${p%/*}/$l ;; esac
	done
	echo "$TARGET$p"
}

# --- the steps of an install

confirm() {
	[ -n "$YES" ] && return
	printf '%s, type yes to go on: ' "$1" >&2
	read -r ok
	[ "$ok" = "yes" ] || exit 1
}

start() {
	[ "$(id -u)" = 0 ] || { echo "error pdinstall needs root"; exit 1; }
	: > "$LOG"
	trap 'fail "the install was interrupted"' INT TERM HUP PIPE
}

check_disk() {
	[ -n "$DISK" ] || usage
	[ -c "/dev/r$DISK" ] || fail "no disk $DISK"
	[ "$DISK" != "$(boot_disk)" ] || fail "$DISK holds the running system"
}

# tar from / to the target. A pipe only tells how its last part ended, and a file that could not be read must not be
# missing on a disk that says it is installed
copy_tar() {
	say "run tar -C / -cf - $* | tar -C $TARGET -xpf -"
	rm -f "$LOG.unread"
	{ tar -C / -cf - "$@" || : > "$LOG.unread"; } 2>> "$LOG" | tar -C "$TARGET" -xpf - >> "$LOG" 2>&1 &&
		[ ! -e "$LOG.unread" ]
}

# the wireless network in use now, for the first start. A drive may remember others from the machines before
copy_wireless() {
	d=$WIFI
	ssid=$(wifiutil info 2>/dev/null | sed -n 's/^ssid:    //p')
	[ -n "$ssid" ] && [ -f "/$d/known" ] || return 0
	line=$(SSID=$ssid awk -F '\t' '($1 "") == (ENVIRON["SSID"] "")' "/$d/known")
	[ -n "$line" ] || return 0
	mkdir -p "$TARGET/$d" && (umask 077 && printf '%s\n' "$line" > "$TARGET/$d/known") &&
		chown 0:80 "$TARGET/$d/known" && chmod 660 "$TARGET/$d/known" || fail "could not copy the wireless network"
}

# the running system onto the target: everything at the top of / except what only exists while running
copy_system() {
	say "step Copying the system"
	say "progress 15"
	# the target may be mounted anywhere, never copy it into itself. Its name is a pattern to tar
	self="^$(printf '%s' "${TARGET#/}" | sed 's/[][*?\\]/\\&/g')"
	set --
	for e in /* /.[!.]*; do
		[ -e "$e" ] || [ -L "$e" ] || continue
		[ "$e" != "$TARGET" ] || continue
		case "$e" in
		/dev|/Volumes|/lost+found|/tmp|/private) ;;
		*) set -- "$@" "${e#/}" ;;
		esac
	done
	# what belongs to this machine stays here and is made new at the first start: host keys, ids, the network
	# interfaces. The nix daemon's socket and lists of running programs belong to the running system
	copy_tar --exclude "$self" --exclude 'nix/var/nix/daemon-socket/*' --exclude 'nix/var/nix/temproots/*' \
		--exclude 'etc/ssh/ssh_host_*' --exclude etc/machine-id \
		--exclude Library/Preferences/SystemConfiguration/NetworkInterfaces.plist \
		--exclude Library/Preferences/SystemConfiguration/preferences.plist \
		--exclude 'Library/Preferences/SystemConfiguration/org.puredarwin.wifi*' "$@" ||
		fail "copying the system failed: $(tail -n 1 "$LOG")"
	say "progress 70"
	# /private without the running system's temporary and runtime state, its logs, leases, pairings and keys
	copy_tar --exclude "$self" --exclude 'private/tmp/*' --exclude 'private/var/run/*' --exclude 'private/var/tmp/*' \
		--exclude 'private/var/vm/*' --exclude 'private/var/log/*' --exclude 'private/var/db/dhcpclient/*' \
		--exclude private/var/lib/dbus/machine-id --exclude 'private/var/db/secd/*' \
		--exclude 'private/var/db/bluetooth/*' --exclude 'private/var/db/fingerprintd/*' \
		--exclude 'private/var/root/.*_history' private || fail "copying /private failed: $(tail -n 1 "$LOG")"
	if [ -L /tmp ]; then ln -sfn "$(readlink /tmp)" "$TARGET/tmp"; else mkdir -p "$TARGET/tmp"; fi
	mkdir -p "$TARGET/dev" "$TARGET/Volumes" "$TARGET/private/tmp" "$TARGET/private/var/run"
	chmod 1777 "$TARGET/private/tmp"
	copy_wireless
	# the installed system starts the desktop on its own, not the installer
	rm -f "$TARGET/.pd-install-media"
}

used_kb() { df -k "$TARGET" | awk 'NR == 2 { print $3 }'; }

# the chosen system from the cache into the target's store, by pd-update, which has nix check every signature and hash
download_system() {
	say "step Downloading the system"
	say "progress 15"
	say "run pd-update fetch --root $TARGET $GEN"
	before=$(used_kb)
	last=15
	pd-update fetch --root "$TARGET" ${FROM:+--from "$FROM"} "$GEN" >> "$LOG" 2>&1 &
	CHILD=$!
	while kill -0 "$CHILD" 2>/dev/null; do
		sleep 2
		p=$((15 + ($(used_kb) - before) * 1024 * 60 / BYTES))
		[ "$p" -le 74 ] || p=74
		[ "$p" -gt "$last" ] || continue
		last=$p
		say "progress $p"
	done
	wait "$CHILD"
	rc=$?
	CHILD=
	[ "$rc" = 0 ] || fail "the download did not finish: $(last_error < "$LOG")"
	# an older one would take the option for nothing and switch the running system
	grep -q -e '--install)' "$TARGET$GEN/activate" || fail "$GEN is from before systems could be installed by download"

	say "step Setting up the system"
	say "progress 75"
	# generation 1 of the system profile, pd-update adds the next ones
	mkdir -p "$TARGET/nix/var/nix/profiles" "$TARGET/dev" "$TARGET/Volumes"
	ln -sfn "$GEN" "$TARGET/nix/var/nix/profiles/system-1-link"
	ln -sfn system-1-link "$TARGET/nix/var/nix/profiles/system"
	run sh "$TARGET$GEN/activate" --install "$TARGET"
	copy_wireless
	# and the stream chosen here
	stream=$(pd-update channel)
	if [ "$stream" != "$(cat "$TARGET$GEN/channel")" ]; then
		mkdir -p "$TARGET/private/var/db/pd-update"
		echo "$stream" > "$TARGET/private/var/db/pd-update/channel"
	fi
}

flush() { "$SYSTEM/sw/usr/libexec/pdupdatehelper" flush "$1" 2>/dev/null || sync; }

put_system() {
	if [ "$SYS" = medium ]; then copy_system; else download_system; fi
	# on the disk before a loader that starts it
	flush "$TARGET"
	say "progress 85"
}

# where the loader, kernel and default boot args come from: MAIN the loader's name, LOADERS all of them, KERNEL, ARGS
find_loader() {
	MAIN=BOOTX64.EFI
	# the system carries its own, a live CD's ESP is not a partition we can mount
	if [ -n "$GEN" ] && [ -f "$TARGET$GEN/loader/main" ]; then
		MAIN=$(cat "$TARGET$GEN/loader/main")
		LOADERS=$(for f in "$TARGET$GEN/loader/"*.EFI; do inside "${f#"$TARGET"}"; done)
		KERNEL=$(inside "$GEN/kernel")
		ARGS=$TARGET$GEN/boot-args
	else
		if [ -f "$STANDALONE/kernel" ]; then
			src=$STANDALONE
		else
			boot=$(boot_disk)
			mkdir -p "$BOOTESP"
			run mount -t msdos "/dev/${boot}s1" "$BOOTESP"
			src="$BOOTESP/EFI/BOOT"
			[ -f "$BOOTESP/EFI/PureDarwin/kernel" ] && src="$BOOTESP/EFI/PureDarwin"
		fi
		LOADERS=$src/$MAIN KERNEL=$src/kernel ARGS=$src/boot-args.txt
	fi
	MAINFILE=$(printf '%s\n' "$LOADERS" | grep "/$MAIN\$")
	[ -f "$KERNEL" ] && [ -f "$MAINFILE" ] || fail "the system has no kernel and loader"
	[ -r "$ARGS" ] || fail "the system has no boot args"
}

# the boot args the installed system starts with. It boots from its own disk, never a live ramdisk, the root is named by
# its ext4 uuid so another Linux partition on the disk is never taken for it, and pd_system names the kernel's generation
boot_args() {
	args=$(sed -e 's/ *boot-uuid=[^ ]*//' -e 's/ *root-uuid=[^ ]*//' -e 's/ *ext4-uuid=[^ ]*//' -e 's/ *rd=[^ ]*//' \
	    -e 's/ *pd_system=[^ ]*//' "$ARGS" 2>/dev/null)
	[ -n "$GEN" ] && args="$args pd_system=$GEN"
	# ext4-uuid is the filesystem's own uuid, boot-uuid would be matched against the gpt partition's
	printf '%s ext4-uuid=%s' "$args" "$ROOTUUID"
}

# loader_dir NAME LOADER...: a boot directory on the ESP, the loaders after what they load
loader_dir() {
	d=$ESP/EFI/$1
	shift
	mkdir -p "$d" || fail "could not make $d"
	run cp "$KERNEL" "$d/kernel"
	boot_args > "$d/boot-args.txt" || fail "could not write $d/boot-args.txt"
	flush "$ESP"
	for l in "$@"; do run cp "$l" "$d/${l##*/}"; done
}

# loader, kernel and boot-args.txt into EFI/PureDarwin. removable=1 also fills EFI/BOOT, only on a disk we erased
install_loader() {
	esp=$1 removable=$2
	say "step Installing the loader"
	mkdir -p "$ESP"
	run mount -t msdos "/dev/${DISK}s${esp}" "$ESP"
	find_loader
	NEWLOADER=${DISK}s${esp}
	loader_dir PureDarwin "$MAINFILE"
	say "run boot-args: $(cat "$ESP/EFI/PureDarwin/boot-args.txt")"
	if [ "$removable" = 1 ]; then
		# shellcheck disable=SC2086
		loader_dir BOOT $LOADERS
		# the BIOS stages, the new system's or this one's. They look for the boot args by a name without a long form
		rm -rf "$BIOSTMP"
		for b in "$TARGET$GEN/loader/bios" "$SYSTEM/loader/bios"; do
			[ -f "$b/stage1.bin" ] || continue
			cp -R "$b" "$BIOSTMP" || fail "could not copy the BIOS loader"
			run cp "$ESP/EFI/BOOT/boot-args.txt" "$ESP/EFI/BOOT/BOOTARGS.TXT"
			break
		done
	fi
	flush "$ESP"
	say "progress 92"
}

# the BIOS loader into the MBR and the gap before the ESP, the protective partition entry in the MBR stays
bios_loader() {
	[ -d "$BIOSTMP" ] || return 0
	# a BIOS starts disks with 512 byte sectors only, others refuse such a read
	if ! when_free dd if="/dev/r$DISK" of=/dev/null bs=512 count=1 >> "$LOG" 2>&1; then
		say "run no BIOS loader, $DISK has large sectors"
		rm -rf "$BIOSTMP"
		return 0
	fi
	stage2=$((($(wc -c < "$BIOSTMP/stage2.bin") + 511) / 512))
	run dd if="$BIOSTMP/stage2.bin" of="$BIOSTMP/boot" bs=512 conv=sync
	run dd if="$BIOSTMP/payload.bin" of="$BIOSTMP/boot" bs=512 seek="$stage2" conv=sync
	[ $((34 + $(wc -c < "$BIOSTMP/boot") / 512)) -le 2048 ] || fail "the BIOS loader does not fit"
	disk_dd if="/dev/r$DISK" of="$BIOSTMP/mbr" bs=512 count=1
	{ head -c 446 "$BIOSTMP/stage1.bin"; tail -c 66 "$BIOSTMP/mbr"; } > "$BIOSTMP/new"
	[ "$(wc -c < "$BIOSTMP/new")" -eq 512 ] || fail "could not make the boot sector"
	disk_dd if="$BIOSTMP/boot" of="/dev/r$DISK" bs=512 seek=34
	disk_dd if="$BIOSTMP/new" of="/dev/r$DISK" bs=512
	rm -rf "$BIOSTMP"
}

finish() {
	esp=$1 root=$2 removable=$3
	say "step Checking"
	mkdir -p "$TARGET/private/var/log"
	cp "$LOG" "$TARGET/private/var/log/install.log"
	sync
	release || fail "the new disk could not be unmounted"
	run tune2fs -L PureDarwin "/dev/${DISK}s${root}"
	run fsck_msdos -n "/dev/r${DISK}s${esp}"
	run e2fsck -fn "/dev/${DISK}s${root}"
	say "progress 97"
	[ "$removable" != 1 ] || bios_loader
	# without firmware variables, on BIOS for one, there is no entry to add
	say "run pdbless add $DISK $esp /EFI/PureDarwin/$MAIN PureDarwin"
	if ! pdbless add "$DISK" "$esp" "/EFI/PureDarwin/$MAIN" PureDarwin >> "$LOG" 2>&1; then
		if [ "$removable" = 1 ]; then
			say "run pdbless: no firmware entry could be added, the disk boots from EFI/BOOT"
		elif pdbless list 2>/dev/null | grep -q '^Boot[0-9A-F]'; then
			fail "the firmware did not take an entry for the new system"
		else
			say "run pdbless: no firmware variables, add a boot entry for EFI/PureDarwin/$MAIN in the firmware"
		fi
	fi
	UNDO='' NEWLOADER=''
	say "progress 100"
	say "done PureDarwin is installed on ${DISK}s${root}"
}

format_root() {
	say "step Formatting"
	say "progress 8"
	run mke2fs -q -t ext4 -L PDUnfinished "/dev/$1"
	# read before the mount, a mounted block device is busy for tune2fs
	ROOTUUID=$(tune2fs -l "/dev/r$1" 2>/dev/null | awk '/Filesystem UUID/ { print $3 }')
	[ -n "$ROOTUUID" ] || fail "no filesystem uuid on $1"
	mkdir -p "$TARGET"
	MOUNTED=1
	run mount -t ext4 "/dev/$1" "$TARGET"
}

cmd_erase() {
	start
	check_disk
	choose_system
	size=$(whole_disks | awk -v d="$DISK" '$1 == d { print $2 }')
	room $((${size:-0} - ESPBYTES - 2 * 1024 * 1024)) "$DISK"
	confirm "everything on $DISK is deleted"

	say "step Preparing the disk"
	say "progress 2"
	UNDO=erase
	gpt_when_free destroy "$DISK" >> "$LOG" 2>&1
	table create -f "$DISK"
	# the ESP from 1 MiB, the BIOS loader goes before it
	table add -t efi -b 2048 -s 614400 -l EFI "$DISK"
	# the place is named, without it gpt takes the gap in front of the ESP
	table add -t linux-data -b $((2048 + 614400)) -l PureDarwin "$DISK"
	sleep 1
	[ -b "/dev/${DISK}s2" ] || fail "the new partitions did not appear"
	run newfs_msdos -F 32 -v EFI "/dev/r${DISK}s1"
	format_root "${DISK}s2"
	put_system
	install_loader 1 1
	finish 1 2 1
}

# the partition numbers on the disk
parts() { gpt show "$DISK" | awk '$3 ~ /^[0-9]+$/ { print $3 }' | sort -n; }

# an ESP that is already there needs about 40 MB for the loader and kernel, and must not start a PureDarwin yet:
# there is one EFI/PureDarwin, a second system would take the first one's loader
check_esp() {
	mkdir -p "$ESP"
	run mount -t msdos -o rdonly "/dev/${DISK}s$1" "$ESP"
	k=$(df -k "$ESP" | awk 'NR == 2 { print $4 }')
	there=
	[ ! -e "$ESP/EFI/PureDarwin" ] || there=1
	release
	if [ -n "$there" ]; then
		say "run EFI/PureDarwin is on ${DISK}s$1. If its system is gone, delete that folder first"
		fail "$DISK has a PureDarwin already, a second one would replace its loader. Erase the whole disk to install anew"
	fi
	[ "${k:-0}" -ge 65536 ] || fail "the EFI system partition of $DISK has $((${k:-0} / 1024)) MB free, the loader and kernel need 64"
}

cmd_free() {
	start
	check_disk
	gpt show "$DISK" > /dev/null 2>&1 || fail "$DISK has no GPT, use erase"
	gap=$(free_gaps "$DISK" | head -1)
	[ -n "$gap" ] || fail "$DISK has no free space"
	# the gap aligned to 1 MiB at both ends, in 512 byte blocks
	at=${gap% *} size=${gap#* }
	start=$(((at + 2047) / 2048 * 2048))
	size=$(((size - (start - at)) / 2048 * 2048))
	[ "$size" -ge $((8 * 1024 * 1024 * 2)) ] || fail "the largest free gap on $DISK is under 8 GB"
	esp=$(parts_of_type "$DISK" "EFI System" | head -1)
	choose_system
	if [ -n "$esp" ]; then
		room $((size * 512)) "the free space on $DISK"
		check_esp "$esp"
	else
		room $((size * 512 - ESPBYTES)) "the free space on $DISK"
	fi
	confirm "PureDarwin goes into $((size / 2048)) MB of free space on $DISK, nothing else is touched"

	say "step Preparing the disk"
	say "progress 2"
	before=$(parts | tr '\n' ' ')
	if [ -z "$esp" ]; then
		table add -t efi -b "$start" -s 614400 -l EFI "$DISK"
		start=$((start + 614400))
		size=$((size - 614400))
		sleep 1
		esp=$(parts_of_type "$DISK" "EFI System" | head -1)
		[ -n "$esp" ] || fail "the EFI system partition did not appear"
		UNDO=$esp
		run newfs_msdos -F 32 -v EFI "/dev/r${DISK}s${esp}"
		before="$before $esp"
	fi
	table add -t linux-data -b "$start" -s "$size" -l PureDarwin "$DISK"
	sleep 1
	root=$(parts | while read -r i; do
		case " $before " in *" $i "*) ;; *) echo "$i" ;; esac
	done | head -1)
	[ -n "$root" ] || fail "the new partition did not appear"
	UNDO="$UNDO $root"
	[ -b "/dev/${DISK}s${root}" ] || fail "the new partition did not appear"
	format_root "${DISK}s${root}"
	put_system
	install_loader "$esp" 0
	finish "$esp" "$root" 0
}

# into a partition somebody else made and mounted, the rest is left to them
cmd_folder() {
	start
	[ -d "$DISK" ] || fail "no folder $DISK"
	TARGET=$(cd "$DISK" && pwd -P)
	[ "$TARGET" != / ] || fail "$TARGET is the running system"
	line=$(mount | grep -F " on $TARGET (" | tail -n 1)
	[ -n "$line" ] || fail "nothing is mounted on $TARGET, mount the new root partition there first"
	case $line in *"(ext4"*) ;; *) fail "the partition on $TARGET is not ext4, make one with mke2fs -t ext4" ;; esac
	dev=${line%% on *}
	dev=${dev#/dev/}
	# a run that was cut off left this, what it downloaded whole is used again
	mark=$TARGET/.pdinstall-unfinished
	{ [ ! -e "$TARGET/nix/var/nix/profiles" ] && [ ! -e "$TARGET/usr" ]; } || [ -f "$mark" ] ||
		fail "$TARGET holds a system already"
	choose_system
	free=$(df -k "$TARGET" | awk 'NR == 2 { print $4 }')
	[ -f "$mark" ] || room $((free * 1024)) "$TARGET"
	ROOTUUID=$(tune2fs -l "/dev/r$dev" 2>> "$LOG" | awk '/Filesystem UUID/ { print $3 }')
	[ -n "$ROOTUUID" ] || fail "no filesystem uuid on $dev"
	confirm "PureDarwin goes into $TARGET on $dev, no partition or boot entry is changed"
	: > "$mark" || fail "could not write to $TARGET"
	UNDO=folder
	put_system
	find_loader
	mkdir -p "$TARGET/boot" "$TARGET/private/var/log"
	boot_args > "$TARGET/boot/boot-args.txt" || fail "could not write $TARGET/boot/boot-args.txt"
	cp "$LOG" "$TARGET/private/var/log/install.log"
	rm -f "$mark"
	flush "$TARGET"
	UNDO=
	disk=${dev%s*}
	esp=$(parts_of_type "$disk" "EFI System" | head -1)
	say "progress 100"
	say "done PureDarwin is in $TARGET on $dev"
	cat <<EOF

It does not start yet. The loader, the kernel and boot-args.txt go into a folder of their own on an
EFI system partition, and the firmware gets an entry for the loader${esp:+. $disk has one, partition $esp}:

  mkdir -p /Volumes/EFI
  mount -t msdos /dev/${disk}s${esp:-N} /Volumes/EFI
  mkdir -p /Volumes/EFI/EFI/PureDarwin
  cp $KERNEL /Volumes/EFI/EFI/PureDarwin/kernel
  cp $TARGET/boot/boot-args.txt /Volumes/EFI/EFI/PureDarwin/
  cp $MAINFILE /Volumes/EFI/EFI/PureDarwin/
  umount /Volumes/EFI
  pdbless add $disk ${esp:-N} /EFI/PureDarwin/$MAIN PureDarwin

If EFI/PureDarwin is there already, another PureDarwin starts from it and these commands replace its loader.
An update keeps more than one set of these files there, 200 MB free is enough. Then unmount $TARGET.
EOF
}

SYS=medium FROM='' YES='' DISK=''
cmd=${1:-}
[ $# -eq 0 ] || shift
while [ $# -gt 0 ]; do
	case $1 in
	--system) SYS=${2:-}; [ -n "$SYS" ] || usage; shift ;;
	--from) FROM=${2:-}; [ -n "$FROM" ] || usage; shift ;;
	-y) YES=1 ;;
	-*) usage ;;
	*) [ -z "$DISK" ] || usage; DISK=$1 ;;
	esac
	shift
done
case $cmd in
disks) cmd_disks ;;
systems) cmd_systems ;;
erase) cmd_erase ;;
free) cmd_free ;;
folder) [ -n "$DISK" ] || usage; cmd_folder ;;
*) usage ;;
esac
