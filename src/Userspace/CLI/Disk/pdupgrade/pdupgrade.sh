#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pdupgrade: gives a disk with PureDarwin 2026.12 or 2026.12.1 today's system and keeps what the person has on it
# runs from the install drive, whose kernel has the repaired ext4 driver, never on the disk's own system
# the new system gets a partition of its own in the free space behind the old one, which is only read. What is the
# person's is copied over and compared, and the boot files are the last to change. Until then the old system starts,
# from then on the new one, and "back" puts the old boot files back
# without that space, and with enough inside the old partition, the new system is made in place: beside the old one in
# /.pd-upgrade/root, with the person's files as second names of the same files. Then the names at the top of the disk
# change places, see switch.c, and the old system's end up in /Previous System. The disk may not start between that and
# the boot files, starting the install drive again finishes it or takes it back
# its stdout is pdinstall's, one line each: "step <name>", "progress <0-100>", "run <text>", "error <text>", "done <text>",
# and "ask <option> <text>" for what the person has to agree to, "lost <path>" for a file that could not be read
# on the new root, until the person deletes it:
#   /.pd-upgrade/source    the uuid of the old root
#   /.pd-upgrade/seen      what the old filesystem looked like when it was copied
#   /.pd-upgrade/esp       the old boot files
#   /.pd-upgrade/esp.img   the old EFI system partition, when it had to be repaired
#   /.pd-upgrade/ready     everything is copied and compared
#   /.pd-upgrade/switching the boot files are being changed
#   /.pd-upgrade/finished  they are the new system's
#   /.pd-upgrade/returned  they are the old system's again
#   /.pd-upgrade/switch    in place only, the names that change places
set -u

PATH=/usr/sbin:/usr/bin:/sbin:/bin:$PATH
export PATH

LOG=/tmp/pdupgrade.log
O=/Volumes/PDOldRoot
NEWROOT=/Volumes/PDNewRoot
N=$NEWROOT
ESP=/Volumes/PDUpgradeEFI
W=$N/.pd-upgrade
SYSTEM=/run/current-system
HELPER=/usr/libexec/pdupgradehelper
UPDATEHELPER=$SYSTEM/sw/usr/libexec/pdupdatehelper
TABLES=/private/var/db/pdupgrade
MANIFESTS=private/var/db/pd-install
REPORT=private/var/log/pdupgrade.txt
MIB=1048576
ESPMIB=300
# the boot args the old releases' images came with, what else is there was added by the person
OLDARGS="-v debug=0x218 debug=0x210 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 gopprogress=1 -noprogress
gen9_debug=1 ahci_debug=1 csr-active-config=0x23 dtrace_kernel_symbol_mode=1 pdnouveau=1 fbsdkpi_debug=1"

CHILD='' FAILED='' KEEP='' GEN='' BYTES=0 NEW='' STATE='' OWNESP='' FIRST='' LOOKING='' PLACE='' READONLY=''

say() { echo "$*"; echo "$*" >> "$LOG"; }

fail() {
	[ -z "$FAILED" ] || exit 1
	FAILED=1
	trap '' INT TERM HUP PIPE
	say "error $*"
	[ -z "$CHILD" ] || { kill_tree "$CHILD"; wait "$CHILD" 2>/dev/null; }
	[ -z "$KEEP" ] || say "run $KEEP"
	release
	exit 1
}

# a process and all it started, a nix left behind would hold the filesystem
kill_tree() {
	for k in $(ps ax -o pid=,ppid= | awk -v p="$1" '$2 == p { print $1 }'); do kill_tree "$k"; done
	kill "$1" 2>/dev/null
}

run() {
	say "run $*"
	"$@" >> "$LOG" 2>&1 || fail "$* exited with $?"
}

mounted() { mount | grep -qF " on $1 ("; }

unmount() {
	n=0
	while mounted "$1"; do
		umount "$1" 2>> "$LOG" && break
		n=$((n + 1))
		[ "$n" -lt 10 ] || return 1
		sleep 1
	done
	# an empty folder left in /Volumes is a disk on the desktop
	[ ! -d "$1" ] || rmdir "$1" 2>/dev/null
	return 0
}

release() {
	rc=0
	for m in "$ESP" "$N" "$O"; do unmount "$m" || rc=1; done
	return $rc
}

flush() { "$UPDATEHELPER" flush "$1" 2>> "$LOG" || fail "$1 did not take what was written"; }

# an empty file that has to be on the disk before the next step
mark() {
	: > "$W/$1" || fail "could not write $W/$1"
	flush "$N"
}
unmark() {
	for m in "$@"; do rm -f "${W:?}/${m:?}"; done
	flush "$N"
}

usage() {
	cat >&2 <<EOF
usage: pdupgrade find                      the PureDarwin systems on the disks: "old <partition> <release> <state>"
       pdupgrade check <partition>         whether one can be upgraded, nothing is changed
       pdupgrade run <partition> [options] upgrade it and keep the files, or finish an upgrade that was cut off
       pdupgrade back <partition> [-y]     start the old system again, the new one stays on its partition
options: --system <name>   desktop, nvidia or minimal, downloaded, or medium, the system this runs from
         --from <url>      another binary cache than the release stream's
         --replay          the old system was not shut down: write its journal to the disk first
         --damaged         the old filesystem has errors: copy what can be read
         --without-lost    start the new system though some files could not be read
         --no-updates      the boot partition is too small for later updates: upgrade all the same
         -y                do not ask whether to begin
states: old         can be upgraded, check says whether there is room
        ready       everything is copied, run goes on with the boot files
        switching   cut off while the boot files were changed, run or back finishes
        done        the new system starts, back starts the old one again
        returned    the old one starts again, run starts the new one
EOF
	exit 2
}

# the disk with the running system. A live system runs from a ramdisk and has none here
boot_disk() {
	root=$(stat -f %d /)
	for n in /dev/disk*s*; do
		[ -b "$n" ] && [ "$(stat -f %r "$n")" = "$root" ] && { n=${n#/dev/}; echo "${n%s*}"; return; }
	done
}

# --- what is on a partition. Read with debugfs, because mounting would write a journal that is not clean to the disk
# -c leaves the bitmaps alone: after a cut one can be half written, and debugfs refuses the disk because of it

field() { tune2fs -l "/dev/r$1" 2>/dev/null | sed -n "s/^$2: *//p"; }
uuid_of() { field "$1" "Filesystem UUID"; }
peek() { debugfs -c -R "cat $2" "/dev/r$1" 2>/dev/null; }
there() { debugfs -c -R "stat $2" "/dev/r$1" 2>/dev/null | grep -q '^Inode:'; }
release_of() {
	debugfs -c -R "stat /$MANIFESTS/current" "/dev/r$1" 2>/dev/null | sed -n 's/^Fast link dest: "\(.*\)\.manifest"$/\1/p'
}
# the filesystem as it is now, any use of it changes the counters or the journal's sequence
seen() { dumpe2fs -h "/dev/r$1" 2>/dev/null | cksum; }

partitions() { for n in /dev/"$1"s*; do [ ! -b "$n" ] || echo "${n#/dev/}"; done; }

# the new root made for the old one with UUID on DISK, and where the upgrade stands
find_new() {
	NEW='' STATE=old PLACE=''
	for p in $(partitions "$1"); do
		[ "$(peek "$p" /.pd-upgrade/source)" = "$2" ] || continue
		s=
		for m in ready switching finished returned; do there "$p" "/.pd-upgrade/$m" && s=$m; done
		[ -n "$s" ] || continue
		NEW=$p STATE=$s
		[ "$(uuid_of "$p")" != "$2" ] || in_place
		# a cut while a mark took the place of another one
		! there "$p" /.pd-upgrade/switching || STATE=switching
		[ "$STATE" != finished ] || STATE="done"
		return
	done
}

# the old root is the new one too
in_place() { PLACE=1 N=$O W=$O/.pd-upgrade; }

cmd_find() {
	: > "$LOG"
	boot=$(boot_disk)
	for b in /dev/disk*s*; do
		[ -b "$b" ] || continue
		part=${b#/dev/}
		[ "${part%s*}" != "$boot" ] || continue
		u=$(uuid_of "$part")
		[ -n "$u" ] || continue
		r=$(release_of "$part")
		[ -n "$r" ] || continue
		find_new "${part%s*}" "$u"
		# what was upgraded brought the old release's manifest along
		[ -n "$PLACE" ] || ! there "$part" /run/current-system || continue
		echo "old $part $r $STATE"
	done
}

# --- look

confirm() {
	[ -t 0 ] && [ -z "$LOOKING" ] || return 1
	printf '%s, type yes to go on: ' "$1" >&2
	read -r ok
	[ "$ok" = "yes" ]
}

# agree FLAG OPTION TEXT: the person has to know this first
agree() {
	[ -z "$1" ] || return 0
	say "ask $2 $3"
	confirm "$3" || fail "stopped, nothing was changed on the old system"
}

start() {
	[ "$(id -u)" = 0 ] || { echo "error pdupgrade needs root"; exit 1; }
	: > "$LOG"
	trap 'fail "it was interrupted"' INT TERM HUP PIPE
	PART=${PART#/dev/}
	case $PART in disk*s*) ;; *) usage ;; esac
	DISK=${PART%s*}
	[ -b "/dev/$PART" ] || fail "no partition $PART"
	[ "$DISK" != "$(boot_disk)" ] || fail "$PART is on the disk with the running system, start from the install drive"
	mount | grep -q "^/dev/${DISK}s" && fail "$DISK is in use, unmount its partitions first"
	OLDUUID=$(uuid_of "$PART")
	OLD=$(release_of "$PART")
	[ -n "$OLDUUID" ] && [ -n "$OLD" ] || fail "$PART holds no PureDarwin 2026.12 or 2026.12.1"
	case $OLD in 2026.12|2026.12.1) ;; *) fail "PureDarwin $OLD on $PART is not known here" ;; esac
	# the names of the partitions made for this old system
	TAG=${OLDUUID%%-*}
	find_new "$DISK" "$OLDUUID"
	[ -z "$PLACE" ] && there "$PART" /run/current-system && fail "$PART has today's kind of system already, pd-update updates it"
	return 0
}

# a cut at the end of an unmount can leave a journal with changes though the flag is gone already
clean_journal() {
	! field "$PART" "Filesystem features" | grep -q needs_recovery || return 1
	! dumpe2fs -h "/dev/r$PART" 2>/dev/null | grep -q '^Journal start: *[1-9]'
}

# the old filesystem, only read. Nobody repairs it here: e2fsck would delete good files on disks these releases wrote to
look() {
	BROKEN=
	say "step Looking at the disk"
	say "progress 2"
	if ! clean_journal; then
		[ -z "$LOOKING" ] || REPLAY=
		agree "$REPLAY" replay "the system on $PART was not shut down. Start it once and shut it down, or let the last changes be written to its disk now"
		run mkdir -p "$O"
		run mount -t ext4 "/dev/$PART" "$O"
		flush "$O"
		unmount "$O" || fail "$PART could not be unmounted"
		clean_journal || fail "the last changes on $PART could not be written"
	fi
	say "run e2fsck -fn /dev/$PART"
	if e2fsck -fn "/dev/$PART" >> "$LOG" 2>&1; then
		say "run $PART holds PureDarwin $OLD, its filesystem is in order"
	else
		BROKEN=1
		agree "$DAMAGED" damaged "the filesystem on $PART has errors. It is left as it is, what can be read is copied and what can't is named"
	fi
	mkdir -p "$O"
	run mount -t ext4 -o rdonly "/dev/$PART" "$O"
	# through a link the install drive's own files would be taken for the disk's
	for d in nix nix/store nix/var private private/etc private/var private/var/db; do
		[ ! -L "$O/$d" ] || fail "/$d on $PART is a link, such a system can't be upgraded. Nothing was changed"
	done
	MANIFEST=$O/$MANIFESTS/$OLD.manifest
	[ -f "$MANIFEST" ] || fail "the list of PureDarwin $OLD's own files on $PART can't be read"
	say "progress 6"
}

mb() { echo $(($1 / 1000000)); }
free_kb() { df -k "$1" | awk 'NR == 2 { print $4 }'; }
used_kb() { df -k "$1" | awk 'NR == 2 { print $3 }'; }

# what went wrong in one short line: nix's last error, else what pd-update said about it
last_error() {
	awk '{ sub(/\r$/, "") }
		/error: / { t = substr($0, index($0, "error: ") + 7); if (t != "") e = t }
		/^pd-update: / { sub(/^pd-update: */, ""); l = $0 }
		END { if (e == "") e = l; print e == "" ? "no reason given" : substr(e, 1, 300) }' |
		sed "s|'\\(https*://[^/']*\\)/[^']*'|\\1|g"
}

# the kind of system the old one was
flavour() {
	awk -F '\t' '
		$7 ~ /^\/System\/Library\/Extensions\/[^\/]*(nvidia|NVIDIA)[^\/]*\.kext$/ { n = 1 }
		$7 ~ /^\/Applications\/[^\/]*\.app$/ { d = 1 }
		END { print n ? "nvidia" : d ? "desktop" : "minimal" }' "$MANIFEST"
}

choose_system() {
	[ -n "$SYS" ] || SYS=$(flavour)
	if [ "$SYS" = medium ]; then
		GEN=$(readlink "$SYSTEM")
		# shellcheck disable=SC2046
		BYTES=$(nix-store -q --size $(nix-store -qR "$GEN") | awk '{ t += $1 } END { printf "%.0f", t }')
	else
		out=$(pd-update check ${FROM:+--from "$FROM"} "$SYS" 2>&1) || {
			printf '%s\n' "$out" >> "$LOG"
			fail "$SYS cannot be downloaded: $(printf '%s\n' "$out" | last_error)"
		}
		# shellcheck disable=SC2046
		set -- $(printf '%s\n' "$out" | tail -n 1)
		GEN=${1:-} BYTES=${2:-0}
	fi
	case $GEN in /nix/store/*) ;; *) fail "$SYS is no system" ;; esac
	case $BYTES in ''|0|*[!0-9]*) fail "the size of $SYS is not known" ;; esac
	say "run $SYS: $GEN, $(mb "$BYTES") MB"
}

firmware() { pdbless order > /dev/null 2>&1; }

find_esp() {
	FIRST=$(gpt show "$DISK" 2>/dev/null | awk '/EFI System/ && $3 ~ /^[0-9]+$/ { print $3; exit }')
	[ -n "$FIRST" ] || fail "$DISK has no EFI system partition"
}

mount_esp() {
	mkdir -p "$ESP"
	READONLY=${2:-}
	run mount -t msdos ${2:+-o "$2"} "/dev/${DISK}s$1" "$ESP"
}
unmount_esp() {
	[ -n "$READONLY" ] || flush "$ESP"
	unmount "$ESP" || fail "the EFI system partition could not be unmounted"
}

# bytes of files, each rounded up to a FAT cluster of 64 KiB
bytes() {
	t=0
	for f in "$@"; do
		[ -f "$f" ] && t=$((t + ($(wc -c < "$f") + 65535) / 65536 * 65536))
	done
	echo "$t"
}

# the folders with a PureDarwin on the first ESP. EFI/BOOT can be another system's, ours has the kernel in it
boot_dirs() { for d in PureDarwin BOOT; do [ ! -f "$ESP/EFI/$d/kernel" ] || echo "$d"; done; }

# what a set of boot files takes, the running system's is as big as the new one's, or a bit bigger
set_bytes() { bytes "$SYSTEM/kernel" "$SYSTEM/loader/"*.EFI; }

# the first ESP: DIRS on it, and room for them. An ESP that can't hold three sets has no room for updates, on UEFI the
# new system gets one of its own then. The BIOS loader knows only the first
look_esp() {
	find_esp
	mount_esp "$FIRST" rdonly
	DIRS=$(boot_dirs)
	[ -n "$DIRS" ] || fail "the EFI system partition of $DISK has no PureDarwin on it"
	one=$(set_bytes) count=0 gone=0
	for d in $DIRS; do
		count=$((count + 1))
		gone=$((gone + $(bytes "$ESP/EFI/$d/kernel" "$ESP/EFI/$d/"*.EFI)))
	done
	have=$(($(free_kb "$ESP") * 1024 + gone))
	unmount_esp
	[ "$have" -ge $((one * count + MIB)) ] ||
		fail "the EFI system partition has room for $(mb "$have") MB and the boot files need $(mb $((one * count))) MB, nothing was changed"
	OWNESP='' SMALL=''
	[ "$have" -ge $((one * (count + 2))) ] || { SMALL=1; ! firmware || OWNESP=1; }
}

# --- the new partition

named() { "$HELPER" table find "/dev/r$DISK" "$1-$TAG" 2>> "$LOG" | head -n 1; }

# the system, what is copied, an eighth for the filesystem's own use and 1 GB to work with
room() {
	# shellcheck disable=SC2046
	set -- $("$HELPER" size "$O" "$MANIFEST")
	COPY=${1:-0} FILES=${2:-0}
	need=$((BYTES + COPY))
	need=$((need + need / 8 + 1000000000))
	ROOTPART=$(named PDUpgrade)
	if [ -n "$ROOTPART" ]; then
		# a run that was cut off made it. Any other filesystem in it is somebody's system
		l=$(field "${DISK}s$ROOTPART" "Filesystem volume name")
		[ -z "$(uuid_of "${DISK}s$ROOTPART")" ] || [ "$l" = PDUnfinished ] ||
			fail "${DISK}s$ROOTPART was made for the upgrade of $PART and holds a system named $l, it is not overwritten"
		have=$(gpt show "$DISK" | awk -v i="$ROOTPART" '$3 == i { printf "%.0f", $2 * 512 }')
		OWNESP=$(named PDUpgradeEFI)
	else
		# shellcheck disable=SC2046
		set -- $("$HELPER" table gap "/dev/r$DISK" 2>> "$LOG")
		have=$((${2:-0} * ${3:-512}))
		[ -z "$OWNESP" ] || have=$((have - ESPMIB * MIB))
		[ "$have" -gt 0 ] || have=0
	fi
	say "run your files $(mb "$COPY") MB, the new system $(mb "$BYTES") MB"
	if [ "$have" -lt "$need" ]; then
		room_inside
		return
	fi
	PLACE='' N=$NEWROOT W=$NEWROOT/.pd-upgrade
	say "run $(mb "$have") MB of free space behind the old system, $(mb "$need") MB needed"
	[ "$have" -ge $((need + BYTES)) ] || say "run note: there is no room for a second system beside the new one, which an update needs"
}

# in place it takes the system, a tenth for the filesystem's own use and 256 MB for what is copied
room_inside() {
	inside=$((BYTES + BYTES / 10 + 256000000))
	free=$(($(free_kb "$O") * 1024))
	# what a run that was cut off has brought already is not needed again
	begun=$(cat "$O/.pd-upgrade/begun" 2>/dev/null)
	[ "${begun%% *}" != "$GEN" ] || free=$((free + ($(used_kb "$O") - ${begun##* }) * 1024))
	why="the new system and your files need $(mb "$need") MB of free space on $DISK behind the old system, there are $(mb "$have") MB"
	[ "$free" -ge "$inside" ] ||
		fail "$why. Beside the old system on $PART it needs $(mb "$inside") MB, $(mb "$free") MB are free. Nothing was changed"
	[ -z "$BROKEN" ] || fail "$why, and a filesystem with errors is not changed. Nothing was changed"
	odd_names
	files=$(df -i "$O" | awk 'NR == 2 { print $(NF - 2) }')
	case $files in ''|*[!0-9]*) ;; *) [ -n "$begun" ] || [ "$files" -ge 80000 ] ||
		fail "$why. On $PART there is room for $files more files and the new system needs 80000. Nothing was changed" ;; esac
	OWNESP='' NEW=$PART
	in_place
	say "run $why. It is made in place: $(mb "$free") MB free on $PART, $(mb "$inside") MB needed"
}

# in place the names below must be free or ours. A link there would lead the renames somewhere else on the disk
odd_names() {
	for d in ".pd-upgrade" "Previous System"; do
		[ -e "$O/$d" ] || [ -L "$O/$d" ] || continue
		if [ -L "$O/$d" ] || [ ! -d "$O/$d" ]; then fail "$why. In place /$d on $PART is in the way, rename it first. Nothing was changed"; fi
		[ "$d" != .pd-upgrade ] || [ ! -f "$O/$d/begun" ] || continue
		[ -z "$(ls -A "$O/$d")" ] || fail "$why. In place /$d on $PART is in the way, rename it first. Nothing was changed"
	done
}

appear() {
	n=0
	while [ ! -b "/dev/$1" ]; do
		n=$((n + 1))
		[ "$n" -lt 20 ] || fail "the partition $1 did not appear"
		sleep 1
	done
}

make_partitions() {
	say "step Making a partition for the new system"
	say "progress 8"
	KEEP="the old system on $PART is as it was. A new run starts the copy over"
	if [ -z "$ROOTPART" ]; then
		# the table as it was, for whoever wants to look at it later
		run mkdir -p "$TABLES"
		run dd if="/dev/r$DISK" of="$TABLES/$DISK.table" bs=512 count=34
		flush "$TABLES"
		unmount "$O" || fail "$PART could not be unmounted"
		if [ -n "$OWNESP" ]; then
			run "$HELPER" table add "/dev/r$DISK" "PDUpgradeEFI-$TAG" efi "$ESPMIB" "PDUpgrade-$TAG" linux 0
		else
			run "$HELPER" table add "/dev/r$DISK" "PDUpgrade-$TAG" linux 0
		fi
		ROOTPART=$(named PDUpgrade)
		OWNESP=$(named PDUpgradeEFI)
		[ -n "$ROOTPART" ] || fail "the new partition is not in the table"
		sleep 1
		appear "${DISK}s$ROOTPART"
		appear "$PART"
		run mkdir -p "$O"
		run mount -t ext4 -o rdonly "/dev/$PART" "$O"
	fi
	NEW=${DISK}s$ROOTPART
	[ -z "$OWNESP" ] || { appear "${DISK}s$OWNESP"; empty_own; }
	# mke2fs makes a file's place per 16 KiB, a person with many small ones needs more
	want=$((FILES + FILES / 4 + 200000))
	if [ $((have / 16384)) -lt "$want" ]; then set -- -N "$want"; else set --; fi
	run mke2fs -q -F -t ext4 -L PDUnfinished "$@" "/dev/$NEW"
	mount_new
	run mkdir -p "$W/esp"
	if [ -f "$TABLES/$DISK.table" ]; then cp "$TABLES/$DISK.table" "$W/"; fi
}

mount_new() {
	mkdir -p "$N"
	run mount -t ext4 ${1:+-o "$1"} "/dev/$NEW" "$N"
}

# --- the new system and the person's files

# the medium's own system into the new store
copy_closure() {
	mkdir -p "$N/nix/store"
	# shellcheck disable=SC2046
	set -- $(nix-store -qR "$GEN")
	[ $# -gt 0 ] || return 1
	for p in "$@"; do
		[ -e "$N$p" ] || tar -C /nix/store -cf - "${p##*/}" | tar -C "$N/nix/store" -xpf - || return 1
	done
	nix-store --dump-db "$@" | nix-store --store "local?root=$N" --load-db
}

# from the disk, not from memory: LIST of what was copied against where it came from
compare() {
	flush "$N"
	unmount "$N" || fail "$NEW could not be unmounted"
	mount_new rdonly
	"$HELPER" compare "$O" "$N" "$W/$1" > /tmp/pdupgrade.compare 2>> "$LOG"
	rc=$?
	cat /tmp/pdupgrade.compare >> "$LOG"
	say "run $(tail -n 1 /tmp/pdupgrade.compare)"
	unmount "$N" || fail "$NEW could not be unmounted"
	mount_new
	[ "$rc" = 0 ] || fail "$(grep -c '^differs' /tmp/pdupgrade.compare) files on the new partition are not like the old ones, see $LOG"
}

bring_system() {
	say "step Bringing the new system"
	say "progress 10"
	: > /tmp/pdupgrade.report
	[ -n "$PLACE" ] || seen "$PART" > "$W/seen"
	if [ -z "$PLACE" ] && [ -d "$O/nix/store" ]; then
		# the packages the person installed, before the new system joins them
		say "run pdupgradehelper nix"
		"$HELPER" nix "$O" "$N" "$W/nix.list" >> /tmp/pdupgrade.report 2>> "$LOG" || fail "$(tail -n 1 "$LOG")"
		[ ! -s "$W/nix.list" ] || compare nix.list
	fi
	before=$(used_kb "$N")
	last=10
	if [ "$SYS" = medium ]; then
		copy_closure >> "$LOG" 2>&1 &
	else
		pd-update fetch --root "$N" ${FROM:+--from "$FROM"} "$GEN" >> "$LOG" 2>&1 &
	fi
	CHILD=$!
	while kill -0 "$CHILD" 2>/dev/null; do
		sleep 2
		p=$((10 + ($(used_kb "$N") - before) * 1024 * 50 / BYTES))
		[ "$p" -le 60 ] || p=60
		[ "$p" -gt "$last" ] || continue
		last=$p
		say "progress $p"
	done
	wait "$CHILD"
	rc=$?
	CHILD=
	[ "$rc" = 0 ] || fail "the new system could not be brought: $(last_error < "$LOG")"
	grep -q -e '--install)' "$N$GEN/activate" || fail "$GEN is from before systems could be installed this way"

	say "step Setting up the new system"
	say "progress 61"
	# generation 1 of the system profile, pd-update adds the next ones
	mkdir -p "$N/nix/var/nix/profiles" "$N/nix/var/nix/gcroots" "$N/dev" "$N/Volumes"
	ln -sfn "$GEN" "$N/nix/var/nix/profiles/system-1-link"
	ln -sfn system-1-link "$N/nix/var/nix/profiles/system"
	[ -z "$PLACE" ] || return 0
	run sh "$N$GEN/activate" --install "$N"
	rm -f "${N:?}/.pd-install-media"
}

# in place: the new system's top level with the person's files in it, and the list of the names that change
begin_inside() {
	KEEP="the old system on $PART is as it was. A new run goes on from here"
	unmount "$O" || fail "$PART could not be unmounted"
	run mkdir -p "$O"
	run mount -t ext4 "/dev/$PART" "$O"
	if [ -f "$W/switch" ]; then
		[ "$("$HELPER" state "$O" 2>> "$LOG")" = old ] || fail "the last upgrade of $PART is not finished"
	fi
	# this file says the folder is ours, so it is the first in it
	begun=$(cat "$W/begun" 2>/dev/null)
	if [ "${begun%% *}" != "$GEN" ]; then
		run mkdir -p "$W"
		echo "$GEN $(used_kb "$O")" > "$W/begun" || fail "could not write $W/begun"
		flush "$O"
	fi
	# only copies and second names are in there as long as no name has moved
	unmark ready source switch
	rm -rf "${W:?}/root" "${W:?}/esp"
	run mkdir -p "$W/root" "$W/esp"
}

stage_inside() {
	# the store is the disk's, the new top level only borrows it
	ln -s ../../nix "$W/root/nix"
	run sh "$O$GEN/activate" --install "$W/root"
	rm -f "${W:?}/root/nix" "${W:?}/root/.pd-install-media"
	say "step Keeping your files, this can take some minutes"
	say "progress 70"
	for c in carry seed; do
		say "run pdupgradehelper $c"
		"$HELPER" "$c" "$O" "$MANIFEST" "$W/root" >> /tmp/pdupgrade.report 2>> "$LOG" || fail "$(tail -n 1 "$LOG")"
	done
	cp /tmp/pdupgrade.report "$O/$REPORT" || fail "could not write the report"
	count_report
	# what stays where it is, the new system's own is not needed
	for d in private Users dev tmp var boot Volumes opt; do rm -rf "${W:?}/root/${d:?}"; done
	names > "$W/switch.new" || fail "could not write the list of names"
	flush "$O"
	run mv "$W/switch.new" "$W/switch"
	flush "$O"
}

# the names at the top of the disk that change places, for pdupgradehelper
names() {
	awk -F '\t' '!/^#/ && $7 ~ /^\/[^\/]+$/ { print substr($7, 2) }' "$MANIFEST" | while IFS= read -r n; do
		case $n in Users|private|opt|nix|dev|Volumes|tmp|var|boot|lost+found) continue ;; esac
		[ -e "$O/$n" ] || [ -L "$O/$n" ] || continue
		[ -e "$W/root/$n" ] || [ -L "$W/root/$n" ] || echo "old $n"
	done
	for f in "$W/root"/* "$W/root"/.[!.]*; do
		n=${f##*/}
		[ -e "$f" ] || [ -L "$f" ] || continue
		if [ -e "$O/$n" ] || [ -L "$O/$n" ]; then echo "both $n"; else echo "new $n"; fi
	done
	echo end
}

count_report() {
	for w in kept new previous replaced restored account kext lost; do
		n=$(grep -c "^$w " "$N/$REPORT")
		[ "$n" = 0 ] || say "run $w: $n"
	done
}

copy_files() {
	say "step Copying your files, this can take some minutes"
	say "progress 66"
	# the machine's state and the accounts are the old system's, the new one's only fill gaps
	run mkdir -p "$W/fresh"
	run mv "$N/private" "$N/Users" "$W/fresh/"
	say "run pdupgradehelper copy"
	"$HELPER" copy "$O" "$MANIFEST" "$N" "$W/files.list" >> /tmp/pdupgrade.report 2>> "$LOG" || fail "$(tail -n 1 "$LOG")"
	mkdir -p "$N/private" "$N/Users"
	"$HELPER" seed "$N" "$MANIFEST" "$W/fresh" >> /tmp/pdupgrade.report 2>> "$LOG" || fail "$(tail -n 1 "$LOG")"
	mkdir -p "$N/private/tmp" "$N/private/var/tmp" "$N/private/var/run" "$N/private/var/log"
	chmod 1777 "$N/private/tmp" "$N/private/var/tmp"
	cp /tmp/pdupgrade.report "$N/$REPORT" || fail "could not write the report"

	say "step Comparing the copies"
	say "progress 78"
	compare files.list
	count_report
}

# the old boot files, for the way back
save_boot() {
	mount_esp "$FIRST" rdonly
	for d in $DIRS; do
		mkdir -p "$W/esp/$d"
		for f in "$ESP/EFI/$d"/*; do
			[ -f "$f" ] || continue
			run cp "$f" "$W/esp/$d/"
			cmp -s "$f" "$W/esp/$d/${f##*/}" || fail "could not save $f"
		done
	done
	unmount_esp
	echo "$FIRST" > "$W/first"
	echo "$OWNESP" > "$W/own"
	echo "$GEN" > "$W/system"
	echo "$OLD" > "$W/release"
	echo "$OLDUUID" > "$W/source"
	flush "$N"
	mark ready
}

# --- the boot files

# the args for the new system: its own, what the person had added, the root by its uuid
new_args() {
	a=$W/esp/PureDarwin/boot-args.txt
	[ -f "$a" ] || a=$W/esp/BOOT/boot-args.txt
	# shellcheck disable=SC2086
	awk -v d="$(cat "$(new_file boot-args)")" -v l="$(cat "$a" 2>/dev/null)" -v o="$(echo $OLDARGS)" -v s="$GEN" -v u="$1" 'BEGIN {
		n = split(o, A, " "); for (i = 1; i <= n; i++) skip[A[i]] = 1
		n = split("rd boot-uuid root-uuid ext4-uuid pd_system", A, " "); for (i = 1; i <= n; i++) drop[A[i]] = 1
		n = split(l, L, " ")
		for (i = 1; i <= n; i++) {
			k = L[i]; sub(/=.*/, "", k)
			if ((L[i] in skip) || (k in drop)) continue
			mine[k] = 1; add = add L[i] " "
		}
		n = split(d, D, " ")
		for (i = 1; i <= n; i++) { k = D[i]; sub(/=.*/, "", k); if (!(k in mine) && !(k in drop)) out = out D[i] " " }
		printf "%s%spd_system=%s ext4-uuid=%s", out, add, s, u
	}'
}

# the old args with the old root named, there are two PureDarwin roots on the disk now
old_args() {
	printf '%s ext4-uuid=%s' "$(sed -e 's/ *ext4-uuid=[^ ]*//' -e 's/ *$//' "$W/esp/$1/boot-args.txt")" "$OLDUUID"
}

# fill DIR NAME WHICH: the boot files of the new or the old system, the loaders after what they load
fill() {
	if [ "$3" = new ]; then
		k=$(new_file kernel) l=$(new_file loader) a=$ARGS
	else
		k=$W/esp/$2/kernel l=$W/esp/$2 a=$(old_args "$2")
	fi
	mkdir -p "$1" || fail "could not make $1"
	run cp "$k" "$1/kernel"
	printf '%s' "$a" > "$1/boot-args.txt" || fail "could not write $1/boot-args.txt"
	# the BIOS loader reads this name, it knows no long ones
	[ "$2" != BOOT ] || run cp "$1/boot-args.txt" "$1/BOOTARGS.TXT"
	flush "$ESP"
	for f in "$l"/*.EFI; do
		[ "$2" = BOOT ] || [ "$3" = old ] || [ "${f##*/}" = "$MAIN" ] || continue
		run cp "$f" "$1/"
		cmp -s "$f" "$1/${f##*/}" || fail "$1/${f##*/} was not written"
	done
	cmp -s "$k" "$1/kernel" || fail "$1/kernel was not written"
	flush "$ESP"
}

# a cut while a FAT is written leaves it damaged, and so can a crash of the old system. The first ESP can have other
# systems' files, so it is kept as it was before it is repaired
mend_first() {
	dev=/dev/r${DISK}s$FIRST
	say "run fsck_msdos -n $dev"
	fsck_msdos -n "$dev" >> "$LOG" 2>&1 && return
	if [ ! -f "$W/esp.img" ]; then
		run dd if="$dev" of="$W/esp.new" bs=65536
		flush "$N"
		run mv "$W/esp.new" "$W/esp.img"
		flush "$N"
	fi
	say "run fsck_msdos -y $dev"
	fsck_msdos -y "$dev" >> "$LOG" 2>&1
	run fsck_msdos -n "$dev"
}

# the new system's own ESP holds nothing else, so it is made anew, whatever a cut left there
empty_own() { run newfs_msdos -F 32 -v EFI "/dev/r${DISK}s$OWNESP"; }

ours() { case $1 in '*'|kernel|boot-args.txt|BOOTARGS.TXT|*.EFI) return 0 ;; esac; return 1; }

# the boot files in EFI/NAME go, the loaders first, a folder without one is passed over
empty_dir() {
	rm -f "${ESP:?}/EFI/${1:?}"/*.EFI
	flush "$ESP"
	rm -f "${ESP:?}/EFI/${1:?}/kernel" "${ESP:?}/EFI/${1:?}/boot-args.txt" "${ESP:?}/EFI/${1:?}/BOOTARGS.TXT"
	flush "$ESP"
}

# change_dir NAME WHICH: EFI/NAME on the first ESP gets the other system's files. Where a second set fits it is written
# beside it and the two folders change places in one write. On a small ESP the old set goes first, its copy is on the
# new root, and until the new one is there only this program can go on
change_dir() {
	d=$ESP/EFI/$1
	new=$ESP/EFI/PDNEW
	rm -rf "${ESP:?}/EFI/PDNEW"
	flush "$ESP"
	need=$(($(set_bytes) + MIB))
	for f in "$d"/*; do ours "${f##*/}" || need=$((need + $(bytes "$f"))); done
	if [ -d "$d" ] && [ $(($(free_kb "$ESP") * 1024)) -ge "$need" ]; then
		mkdir -p "$new"
		for f in "$d"/*; do ours "${f##*/}" || run cp -R "$f" "$new/"; done
		fill "$new" "$1" "$2"
		unmount_esp
		run "$UPDATEHELPER" swap "/dev/r${DISK}s$FIRST" EFI "$1" PDNEW
		mount_esp "$FIRST"
		rm -rf "${ESP:?}/EFI/PDNEW"
		flush "$ESP"
	else
		mkdir -p "$d"
		empty_dir "$1"
		fill "$d" "$1" "$2"
	fi
}

# a file of the new system. Its links name /nix/store, which is the install drive's here
new_file() {
	f=$N$GEN/$1 hops=0
	while [ -L "$f" ] && [ "$hops" -lt 9 ]; do
		t=$(readlink "$f") hops=$((hops + 1))
		case $t in /*) f=$N$t ;; *) f=${f%/*}/$t ;; esac
	done
	echo "$f"
}

read_state() {
	GEN=$(cat "$W/system")
	# after updates it is the generation that is the default now
	l=$(readlink "$N/nix/var/nix/profiles/system" 2>/dev/null)
	g=$(readlink "$N/nix/var/nix/profiles/${l##*/}" 2>/dev/null)
	case $g in /nix/store/*) [ ! -f "$N$g/loader/main" ] || GEN=$g ;; esac
	FIRST=$(cat "$W/first") OWNESP=$(cat "$W/own")
	MAIN=$(cat "$(new_file loader/main)")
	[ -n "$FIRST" ] && [ -n "$MAIN" ] && [ -f "$(new_file kernel)" ] || fail "the new system on $NEW is not whole"
}

stay() {
	KEEP="$DISK may not start until this is finished. Start from the install drive again and choose the same system"
	say "run leave the install drive in until this is finished"
}

fw_entry() { pdbless find "/EFI/PureDarwin/$MAIN" "$DISK" "$1" 2>/dev/null | head -n 1; }
# without an entry the disk starts from EFI/BOOT
or_note() {
	say "run $*"
	"$@" >> "$LOG" 2>&1 || say "run note: the firmware did not take that, the disk starts from EFI/BOOT"
}
# the entry for EFI/PureDarwin on partition $1 comes first, one that is there already keeps its number
entry() {
	firmware || { say "run no firmware variables, the disk starts from EFI/BOOT"; return; }
	e=$(fw_entry "$1")
	if [ -z "$e" ]; then
		or_note pdbless add "$DISK" "$1" "/EFI/PureDarwin/$MAIN" PureDarwin
	else
		or_note pdbless order "$e$(pdbless order | tr ',' '\n' | grep -vixF "$e" | sed 's/^/,/' | tr -d '\n')"
	fi
}

finish() {
	read_state
	if [ -z "$WITHOUTLOST" ] && [ "$STATE" = ready ] && grep -q '^lost ' "$N/$REPORT"; then
		grep '^lost ' "$N/$REPORT" > /tmp/pdupgrade.lost
		while IFS= read -r l; do say "$l"; done < /tmp/pdupgrade.lost
		KEEP="the old system on $PART is as it was, the copy on $NEW stays for the next run"
		agree '' without-lost "$(grep -c '^lost ' "$N/$REPORT") files could not be read and are not in the new system, the list is above"
	fi
	stay
	mark switching
	unmark returned finished
	if [ -n "$PLACE" ]; then
		say "step Switching to the new system"
		say "progress 84"
		run "$HELPER" switch "$O"
	fi
	say "step Installing the boot files"
	say "progress 88"
	ARGS=$(new_args "$(uuid_of "$NEW")")
	say "run boot-args: $ARGS"
	case $ARGS in *" ext4-uuid="????????-*) ;; *) fail "no filesystem uuid on $NEW" ;; esac
	if [ -n "$OWNESP" ]; then
		empty_own
		mount_esp "$OWNESP"
		for d in PureDarwin BOOT; do
			mkdir -p "$ESP/EFI/$d"
			fill "$ESP/EFI/$d" "$d" new
		done
		unmount_esp
		run fsck_msdos -n "/dev/r${DISK}s$OWNESP"
		# the first ESP keeps this generation for good, for a firmware that starts nothing else
		ln -sfn "$GEN" "$N/nix/var/nix/gcroots/pd-boot-first"
		flush "$N"
		entry "$OWNESP"
	fi
	mend_first
	mount_esp "$FIRST"
	for s in "$W/esp"/*; do change_dir "${s##*/}" new; done
	unmount_esp
	run fsck_msdos -n "/dev/r${DISK}s$FIRST"
	[ -n "$OWNESP" ] || [ ! -d "$W/esp/PureDarwin" ] || entry "$FIRST"
	close_up data PureDarwin
	mount_new
	mark finished
	unmark switching
	cp "$LOG" "$N/private/var/log/pdupgrade.log"
	flush "$N"
	KEEP=
	release || fail "$NEW could not be unmounted"
	run e2fsck -fn "/dev/$NEW"
	say "progress 100"
	[ -z "$PLACE" ] || { say "done $PART has the new system and your files. The old one's files are in /Previous System, pdupgrade back $PART brings it back"; return; }
	say "done the new system is on $NEW with your files. The old one stays on $PART as it was, pdupgrade back $PART starts it again"
}

# with everything unmounted: the name of the new root, and which ESP is the disk's. pd-update takes the first of that
# type, so the small one becomes a plain data partition while the new system starts
close_up() {
	say "step Checking"
	say "progress 96"
	release || fail "$DISK could not be unmounted"
	[ -n "$PLACE" ] || run tune2fs -L "$2" "/dev/$NEW"
	if [ -n "$OWNESP" ]; then
		run "$HELPER" table type "/dev/r$DISK" "$FIRST" "$1"
		sleep 1
		appear "$NEW"
	fi
}

prepare() {
	look
	# in place nothing has moved yet, and what the old system did since then has to be in the new one
	[ -z "$PLACE" ] || STATE=old
	if [ "$STATE" = ready ] && [ "$(seen "$PART")" != "$(peek "$NEW" /.pd-upgrade/seen)" ]; then
		say "run the old system was used since its files were copied, they are copied again"
		STATE=old
	fi
	[ "$STATE" = old ] || return 0
	look_esp
	choose_system
	room
	[ -z "$SMALL" ] || [ -n "$OWNESP" ] ||
		agree "$NOUPDATES" no-updates "the upgrade works and your files are kept, but this disk can't take later updates because its boot partition is too small. A fresh install avoids that, it erases the disk"
}

cmd_check() {
	LOOKING=1
	start
	case $STATE in old|ready) prepare ;; esac
	release || fail "$DISK could not be unmounted"
	say "done $PART holds PureDarwin $OLD, $STATE"
}

cmd_run() {
	start
	[ "$STATE" != "done" ] || fail "$PART was upgraded already, the new system is on $NEW"
	run "$HELPER" table settle "/dev/r$DISK"
	appear "$PART"
	case $STATE in old|ready) prepare ;; esac
	if [ "$STATE" = old ] && [ -n "$PLACE" ]; then
		[ -n "$YES" ] || confirm "PureDarwin $OLD on $PART gets the new system in place, your files stay, the old system's go to /Previous System" ||
			fail "stopped, nothing was changed"
		begin_inside
		bring_system
		stage_inside
		save_boot
		STATE=ready
	elif [ "$STATE" = old ]; then
		[ -n "$YES" ] || confirm "PureDarwin $OLD on $PART stays as it is, the new system and a copy of your files go into the free space behind it" ||
			fail "stopped, nothing was changed"
		make_partitions
		bring_system
		copy_files
		save_boot
		STATE=ready
	else
		say "run $NEW has the new system and your files, the boot files are next"
		[ "$STATE" != returned ] || [ "$(seen "$PART")" = "$(peek "$NEW" /.pd-upgrade/seen)" ] ||
			say "run the old system was used since the upgrade, what you made there stays on $PART, the new one does not have it"
		[ -n "$YES" ] || confirm "the disk starts the new system on $NEW from now on" || fail "stopped, nothing was changed"
		mount_new
	fi
	finish
}

cmd_back() {
	start
	case $STATE in
	old|ready) fail "the old system on $PART starts already" ;;
	returned) fail "the old system on $PART starts again already" ;;
	esac
	run "$HELPER" table settle "/dev/r$DISK"
	appear "$NEW"
	if [ -z "$PLACE" ]; then
		say "run what you made or changed in the new system since the upgrade stays on $NEW, the old system does not have it"
	else
		say "run what you changed in /etc, /Applications, /Library and /usr/local since the upgrade goes to /Upgraded System"
	fi
	[ -n "$YES" ] || confirm "the disk starts PureDarwin $OLD on $PART again" || fail "stopped, nothing was changed"
	mount_new
	# cut off after its last step, which only the journal knew
	[ -z "$PLACE" ] || [ -e "$W" ] || fail "the old system on $PART starts already"
	read_state
	if [ -n "$PLACE" ] && [ "$STATE" = "done" ] && [ "$("$HELPER" state "$O" 2>> "$LOG")" != new ]; then
		fail "/Previous System on $PART is not whole any more, the old system can't come back"
	fi
	stay
	mark switching
	unmark finished
	if [ -n "$PLACE" ]; then
		say "step Putting the old system back"
		say "progress 20"
		run "$HELPER" back "$O"
	fi
	say "step Putting the old boot files back"
	say "progress 40"
	mend_first
	mount_esp "$FIRST"
	for s in "$W/esp"/*; do change_dir "${s##*/}" old; done
	unmount_esp
	run fsck_msdos -n "/dev/r${DISK}s$FIRST"
	if [ -n "$OWNESP" ]; then
		empty_own
		e=
		firmware && e=$(fw_entry "$OWNESP")
		[ -z "$e" ] || or_note pdbless remove "$e"
	fi
	# firmware that lost its variables starts another system's EFI/BOOT. An entry that is there keeps its place
	[ ! -d "$W/esp/PureDarwin" ] || ! firmware || [ -n "$(fw_entry "$FIRST")" ] || entry "$FIRST"
	close_up efi "PureDarwin new"
	mount_new
	if [ -n "$PLACE" ]; then
		# files made since are in there, the person deletes it
		i='' to="$O/Upgraded System"
		while [ -e "$to$i" ] || [ -L "$to$i" ]; do i=$((${i:-1} + 1)); done
		rmdir "$O/Previous System" 2>/dev/null
		run mv "$W" "$to$i"
		flush "$O"
	else
		mark returned
		unmark switching
	fi
	KEEP=
	release || fail "$NEW could not be unmounted"
	say "progress 100"
	[ -z "$PLACE" ] || { say "done PureDarwin $OLD on $PART is back. What the new system had is in ${to#"$O"}$i"; return; }
	say "done PureDarwin $OLD on $PART starts again. The new system and what you made in it stay on $NEW"
}

SYS='' FROM='' YES='' PART='' REPLAY='' DAMAGED='' WITHOUTLOST='' NOUPDATES=''
cmd=${1:-}
[ $# -eq 0 ] || shift
while [ $# -gt 0 ]; do
	case $1 in
	--system) SYS=${2:-}; [ -n "$SYS" ] || usage; shift ;;
	--from) FROM=${2:-}; [ -n "$FROM" ] || usage; shift ;;
	--replay) REPLAY=1 ;;
	--damaged) DAMAGED=1 ;;
	--without-lost) WITHOUTLOST=1 ;;
	--no-updates) NOUPDATES=1 ;;
	-y) YES=1 ;;
	-*) usage ;;
	*) [ -z "$PART" ] || usage; PART=$1 ;;
	esac
	shift
done
case $cmd in
find) cmd_find ;;
check) cmd_check ;;
run) cmd_run ;;
back) cmd_back ;;
*) usage ;;
esac
