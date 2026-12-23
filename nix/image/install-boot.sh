#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# install-boot - put this generation's loader, kernel collection and boot-args on the EFI system partition
# usage: install-boot             make this generation the boot default, the one booted now stays as previous
#        install-boot --confirm   at boot, from /etc/rc.server: a new default that came up is kept first
# a boot directory is a loader with its kernel and boot-args.txt beside it, xnu-loader reads both from its own
# directory first. boot-args.txt names the generation (pd_system=), which rc.server makes the running one, so a kernel
# always gets its own system. A directory the firmware may start is never written to:
#   with firmware variables      EFI/PureDarwin is the default, EFI/PureDarwin/previous the generation before it.
#                                While the default is rewritten previous is first in BootOrder, and a new default is
#                                tried once through BootNext, so one that never reaches userland leaves the next
#                                reset to previous. pd_trial=1 in its args makes the kernel restart by itself after a
#                                panic, --confirm makes that a 0 before the default is first, so it can't loop. A hang
#                                without a panic needs the reset button. A rollback and previous never have it
#                                EFI/BOOT keeps the generation the disk was installed with
#   without (BIOS, 32-bit UEFI)  a new directory changes places with EFI/BOOT, and with EFI/PureDarwin when it is
#                                there, in one write to the disk. There is no second entry to fall back to, a system
#                                that does not start needs an install medium
# the generations named on the ESP are garbage collector roots, a kernel must not outlive its system
set -u
PATH=/usr/sbin:/usr/bin:/sbin:/bin:$PATH

system=@system@
# this generation's own tools, the running one may be older
helper=$system/sw/usr/libexec/pdupdatehelper
bless=$system/sw/usr/sbin/pdbless
fsck=$system/sw/sbin/fsck_msdos
state=/var/db/pd-update
roots=/nix/var/nix/gcroots/pd-boot
log=/var/log/pd-boot.log
mnt=/Volumes/PDBootESP
esp=
mounted=

say() { echo "install-boot: $*"; }
cleanup() {
  # an empty folder left in /Volumes is a disk on the desktop
  [ -z "$mounted" ] || { "$helper" unmount "$esp" && rmdir "$esp"; }
  mounted=
}
trap 'cleanup; exit 1' INT TERM
die() {
  echo "install-boot: $*" >&2
  cleanup
  exit 1
}

# the pd_system= of a boot-args file, and of this boot
pd_of() { [ -f "$1" ] && tr ' ' '\n' < "$1" | sed -n 's/^pd_system=//p' | tail -n 1; }
booted_pd() { sysctl -n kern.bootargs 2>/dev/null | tr ' ' '\n' | sed -n 's/^pd_system=//p' | tail -n 1; }

# the generation that booted: the loader named it, or the running link when it predates pd_system
booted() {
  b=$(booted_pd)
  [ -n "$b" ] || b=$(readlink /run/current-system 2>/dev/null)
  echo "$b"
}

# the file name of a generation's main loader, BOOTX64.EFI or BOOTAA64.EFI
loader_of() { cat "$1/loader/main" 2>/dev/null; }

# whole DIR: all three files are there, with what their generation has when that is known
whole() {
  [ -f "$1/$ldr" ] && [ -f "$1/kernel" ] && [ -f "$1/boot-args.txt" ] || return 1
  g=$(pd_of "$1/boot-args.txt")
  [ -n "$g" ] && [ -f "$g/kernel" ] || return 0
  cmp -s "$g/kernel" "$1/kernel" && cmp -s "$g/loader/$ldr" "$1/$ldr"
}

# bytes in the files named, each rounded up to 64 KiB for FAT clusters
bytes() {
  t=0
  for f in "$@"; do
    [ -f "$f" ] || continue
    t=$((t + ($(wc -c < "$f") + 65535) / 65536 * 65536))
  done
  echo "$t"
}
free_bytes() {
  k=$(df -k "$esp" | awk 'NR == 2 { print $4 }')
  echo $((${k:-0} * 1024))
}

# the boot args added on this machine: what booted, less the booted generation's defaults and pd_system
local_args() {
  awk -v b="$1" -v d="$2" 'BEGIN {
    m = split(d, D, " "); for (i = 1; i <= m; i++) dd[D[i]] = 1
    n = split(b, B, " "); out = ""
    for (i = 1; i <= n; i++) {
      k = B[i]; sub(/=.*/, "", k)
      if (!(B[i] in dd) && k != "pd_system" && k != "pd_trial") out = out (out == "" ? "" : " ") B[i]
    }
    print out
  }'
}

# a generation's defaults with this machine's args over them, a key set here wins, then pd_system
merge_args() {
  awk -v d="$1" -v l="$2" -v s="$3" 'BEGIN {
    n = split(l, L, " "); for (i = 1; i <= n; i++) { k = L[i]; sub(/=.*/, "", k); lk[k] = 1 }
    m = split(d, D, " "); out = ""
    for (i = 1; i <= m; i++) {
      k = D[i]; sub(/=.*/, "", k)
      if (!(k in lk) && k != "pd_system" && k != "pd_trial") out = out (out == "" ? "" : " ") D[i]
    }
    for (i = 1; i <= n; i++) out = out (out == "" ? "" : " ") L[i]
    print out (out == "" ? "" : " ") "pd_system=" s
  }'
}

find_esp() {
  where=$("$helper" esp) || return 1
  # shellcheck disable=SC2086
  set -- $where
  disk=$1 part=$2 dev=$3 esp=$4
}
mount_esp() {
  find_esp || die "no EFI system partition to put the boot files on"
  # a killed run left it mounted, it needs its check as well
  if [ "$esp" = "$mnt" ]; then
    "$helper" unmount "$esp" && esp=-
  fi
  if [ "$esp" = - ]; then
    # power lost while a file or directory was removed here can leave a name that gives an I/O error for ever
    out=$("$fsck" -y "/dev/r${dev#/dev/}" 2>&1) || { echo "$out" >&2; die "$dev has errors that could not be repaired, nothing was changed"; }
    case $out in *MODIFIED*) say "$dev was not whole, repaired" ;; esac
    esp=$mnt
    mkdir -p "$esp"
    "$helper" mount "$dev" "$esp" || die "could not mount $dev"
    mounted=1
  fi
}

# --- firmware entries, through PDEFIVariables

# the entry for a loader path on this disk, empty when the firmware has none
fw_find() { "$bless" find "$1" "$disk" "$part" 2>/dev/null | head -n 1; }
fw_top() { "$bless" order 2>/dev/null | cut -d, -f1; }
# the entries given go first in BootOrder, in that order, the rest keep theirs
fw_first() {
  o=$("$bless" order | awk -v f="$*" 'BEGIN { FS = "," }
    { n = split(f, F, " "); out = ""
      for (i = 1; i <= n; i++) { seen[toupper(F[i])] = 1; out = out (out == "" ? "" : ",") F[i] }
      for (i = 1; i <= NF; i++) if (!(toupper($i) in seen)) out = out (out == "" ? "" : ",") $i
      print out }')
  [ "$("$bless" order)" = "$o" ] || "$bless" order "$o"
  [ "$(fw_top)" = "$1" ]
}

# all that was written to the ESP is on the disk after this. FAT has no journal: what was removed has to be gone before
# its clusters are written again
flush() { "$helper" flush "$esp" || die "$esp did not take what was written, run this again"; }
drop() {
  rm -rf "${1:?}" || die "could not remove $1"
  flush
}

# fill DIR FROM ARGS: a loader, kernel and boot-args.txt into the new directory DIR, from a generation or from an
# ESP directory
fill() {
  mkdir -p "$1" || return 1
  if [ -d "$2/loader" ]; then
    cp "$2/loader/$ldr" "$2/kernel" "$1/" || return 1
  else
    cp "$2/$ldr" "$2/kernel" "$1/" || return 1
  fi
  printf '%s' "$3" > "$1/boot-args.txt" || return 1
  flush
}

# end_trial DIR: the args in DIR no longer restart after a panic. One byte in place, a cut leaves the old or the new
end_trial() {
  at=$(awk '{ i = index($0, "pd_trial=1"); if (i) print i + 8; exit }' "$1/boot-args.txt")
  [ -n "$at" ] || return 0
  printf 0 | dd of="$1/boot-args.txt" bs=1 seek="$at" conv=notrunc 2>/dev/null
  "$helper" flush "$esp" && ! grep -q 'pd_trial=1' "$1/boot-args.txt"
}

confirm() {
  [ -n "$(booted_pd)" ] && [ -x "$bless" ] && "$bless" order > /dev/null 2>&1 && find_esp 2>/dev/null || return 0
  trial=$(cat "$state/boot-trial" 2>/dev/null)
  ldr=$(loader_of "$system")
  dent=$(fw_find "/EFI/PureDarwin/$ldr")
  [ -n "$dent" ] || return 0
  if [ "$("$bless" current 2>/dev/null)" = "$dent" ]; then
    # before it becomes the first entry, a default that restarts after every panic would never end
    case " $(sysctl -n kern.bootargs) " in *' pd_trial=1 '*)
      mount_esp
      end_trial "$esp/EFI/PureDarwin" || { say "the boot args could not be changed, previous stays first"; cleanup; return 0; }
      cleanup
      sysctl kern.pd_trial=0 > /dev/null ;;
    esac
    if [ "$(fw_top)" != "$dent" ]; then
      fw_first "$dent" || { say "the firmware did not take $dent as its first entry"; return 0; }
      say "$system came up, it stays the boot default"
    fi
    if [ -f "$state/boot-failed" ]; then
      grep -vxF "$system" "$state/boot-failed" > "$state/boot-failed.new"
      mv -f "$state/boot-failed.new" "$state/boot-failed"
    fi
  elif [ -n "$trial" ] && [ "$trial" != "$system" ]; then
    echo "$trial" >> "$state/boot-failed"
    say "$trial did not come up, $system keeps booting first, pd-update rollback makes it the default again"
  fi
  rm -f /var/db/pd-update/boot-trial
}

if [ "${1:-}" = --confirm ]; then
  mkdir -p "$state"
  # an installed system has no tee, and without a reader the first message would end confirm half way
  confirm 2>&1 | while read -r l; do echo "$l"; echo "$l" >> "$log"; done
  exit 0
fi

[ "$(id -u)" = 0 ] || die "needs root"
ldr=$(loader_of "$system")
[ -n "$ldr" ] && [ -f "$system/kernel" ] || die "$system carries no loader and kernel"
mount_esp
pd=$esp/EFI/PureDarwin
mkdir -p "$state" "$roots"

# the root of a generation, made before the ESP names it
root_for() { [ -L "$roots/${1##*/}" ] || ln -s "$1" "$roots/${1##*/}"; }
for d in "$esp/EFI/BOOT" "$pd" "$pd/previous"; do
  g=$(pd_of "$d/boot-args.txt")
  [ -n "$g" ] && [ -d "$g" ] && root_for "$g"
done
root_for "$system"

# the args this boot used: the ESP file that names the booted generation, else the one the firmware likely ran
d0=$(pd_of "$pd/boot-args.txt")
p0=$(pd_of "$pd/previous/boot-args.txt")
b=$(booted)
src=
for f in "$pd" "$pd/previous" "$esp/EFI/BOOT"; do
  [ -n "$b" ] && [ "$(pd_of "$f/boot-args.txt")" = "$b" ] && { src=$f; break; }
done
if [ -z "$src" ]; then
  for f in "$pd" "$esp/EFI/BOOT"; do
    [ -f "$f/boot-args.txt" ] && { src=$f; break; }
  done
fi
if [ -n "$src" ]; then
  cur=$(cat "$src/boot-args.txt")
else
  cur=$(sysctl -n kern.bootargs)
fi
defaults=
[ -n "$b" ] && [ -f "$b/boot-args" ] && defaults=$(cat "$b/boot-args")
here=$(local_args "$cur" "$defaults")
args=$(merge_args "$(cat "$system/boot-args")" "$here" "$system")

# room BYTES: what is about to be written has to fit before anything is changed
room() {
  free=$(free_bytes)
  [ "$1" -le $((free - 262144)) ] ||
    die "the EFI system partition has $((free / 1048576)) MiB free, the boot files need $((($1 - free + 262144) / 1048576 + 1)) MiB more, nothing was changed"
}

# rc.server makes the running system follow the kernel that booted. A generation from before the boot files has none,
# and has to have it before a new kernel can start
follow_kernel() {
  [ -e /etc/rc.server ] || [ -L /etc/rc.server ] ||
    { cp "$system/sw/etc/rc.server" /etc/rc.server.new && chmod 555 /etc/rc.server.new &&
      mv /etc/rc.server.new /etc/rc.server; } || die "could not add /etc/rc.server, nothing was changed"
  # and the system itself is on the disk before the ESP names it
  "$helper" flush / || die "the system did not reach the disk, nothing was changed"
}

# --- with firmware variables: two directories, two entries

failed() { grep -qxF "$1" "$state/boot-failed" 2>/dev/null; }

with_entries() {
  dent=$(fw_find "/EFI/PureDarwin/$ldr")
  pent=$(fw_find "/EFI/PureDarwin/previous/$ldr")
  drop "$pd/previous.new"
  ready=
  if [ "$d0" = "$system" ] && whole "$pd"; then
    ready=1
    if [ -n "$dent" ] && [ "$(fw_top)" = "$dent" ] && [ ! -s "$state/boot-trial" ]; then
      say "$system is already the boot default"
      return 0
    fi
  fi

  # previous: the generation that booted, as it is known to come up. When that is this one, what previous holds
  # already if it is this one too, else the old default unless it failed its trial
  p=
  if [ -n "$b" ] && [ "$b" != "$system" ]; then
    p=$b
  elif [ "$p0" = "$system" ] && whole "$pd/previous"; then
    : # an old default that has not come up yet must not be all there is while this one is written
  elif [ -n "$d0" ] && [ "$d0" != "$system" ] && ! failed "$d0" && whole "$pd"; then
    p=$d0
  fi
  psrc=
  pargs=
  if [ -n "$p" ] && ! { [ "$p" = "$p0" ] && whole "$pd/previous"; }; then
    if [ -f "$p/kernel" ] && [ "$(loader_of "$p")" = "$ldr" ]; then
      psrc=$p
      pdef=
      [ -f "$p/boot-args" ] && pdef=$(cat "$p/boot-args")
      pargs=$(merge_args "$pdef" "$here" "$p")
    elif [ -n "$src" ] && [ "$src" != "$pd/previous" ] && whole "$src"; then
      # a generation from before the boot files were in the system: what booted it, named
      psrc=$src
      pargs=$(merge_args "$(cat "$src/boot-args.txt")" "" "$p")
    fi
  fi

  need=0
  [ -n "$psrc" ] && need=$(bytes "$psrc/kernel" "$psrc/$ldr" "$psrc/loader/$ldr")
  [ -n "$ready" ] || need=$((need + $(bytes "$system/kernel" "$system/loader/$ldr")))
  # what is about to be removed makes room too
  gain=$(bytes "$pd/next/"*)
  [ -n "$psrc" ] && gain=$((gain + $(bytes "$pd/previous/"*)))
  room $((need - gain))
  drop "$pd/next"
  mkdir -p "$pd" || die "could not write $pd"

  follow_kernel
  if [ -n "$psrc" ]; then
    root_for "$p"
    say "previous: $p"
    # the loader goes first, the firmware passes over a directory without one
    rm -f "${pd:?}/previous/${ldr:?}"
    flush
    drop "$pd/previous"
    fill "$pd/previous.new" "$psrc" "$pargs" || die "could not write $pd/previous, the default is as it was"
    mv "$pd/previous.new" "$pd/previous" || die "could not rename $pd/previous.new"
    flush
  fi
  if whole "$pd/previous"; then
    [ -n "$pent" ] || {
      "$bless" add "$disk" "$part" "/EFI/PureDarwin/previous/$ldr" "PureDarwin previous" last > /dev/null
      pent=$(fw_find "/EFI/PureDarwin/previous/$ldr")
    }
    # from here until the default has come up once, previous starts
    # shellcheck disable=SC2086
    [ -n "$pent" ] && fw_first $pent $dent ||
      die "the firmware does not take the previous system as its first entry, the default is as it was"
  elif [ -f "$pd/kernel" ] && [ -z "$ready" ]; then
    die "there is no previous system to start while the default is written, it is as it was"
  else
    pent=
  fi

  if [ -z "$ready" ]; then
    say "default: $system"
    trial=
    [ -z "$pent" ] || [ -n "${PD_ROLLBACK:-}" ] || trial=" pd_trial=1"
    fill "$pd/next" "$system" "$args$trial" || die "could not write the new boot files, previous starts next"
    # a trial still waiting for its boot would start this, and the loader goes first and comes last, the firmware
    # passes over a directory without one
    if [ -n "$pent" ]; then "$bless" next "$pent"; fi
    rm -f /var/db/pd-update/boot-trial "${pd:?}/${ldr:?}"
    flush
    for f in kernel boot-args.txt "$ldr"; do
      [ "$f" != "$ldr" ] || flush
      rm -f "${pd:?}/${f:?}"
      mv "$pd/next/$f" "$pd/$f" || die "could not rename the new boot files into $pd, previous starts next"
    done
    flush
    drop "$pd/next"
    whole "$pd" || die "the new boot files did not reach the disk whole, previous starts next"
    say "boot-args: $args"
  fi
  if [ -z "$dent" ]; then
    "$bless" add "$disk" "$part" "/EFI/PureDarwin/$ldr" PureDarwin last > /dev/null
    dent=$(fw_find "/EFI/PureDarwin/$ldr")
    [ -n "$dent" ] || die "the firmware did not take an entry for the new default"
  fi
  if [ -n "$pent" ]; then
    # tried once, previous starts if it never comes up
    # shellcheck disable=SC2086
    fw_first $pent $dent || die "the firmware does not take the previous system as its first entry"
    "$bless" next "$dent" || die "the firmware did not take the new default for the next boot, previous starts"
    echo "$system" > "$state/boot-trial"
    say "the next boot tries it once, previous starts if it fails"
  else
    end_trial "$pd" || die "the boot args could not be changed"
    fw_first "$dent" || die "the firmware did not take the new default"
  fi
}

# --- without firmware variables: the directory the firmware starts is exchanged whole

swap_in() {
  d=$esp/EFI/$1
  new=$esp/EFI/PDNEW
  [ -f "$d/$ldr" ] && [ -f "$d/kernel" ] || return 1
  found=1
  if [ "$(pd_of "$d/boot-args.txt")" = "$system" ] && whole "$d"; then
    say "EFI/$1 has $system already"
    return 0
  fi
  say "EFI/$1: $system"
  mkdir -p "$new" || die "could not write $new, EFI/$1 is as it was"
  # what else is in there stays, a device tree, firmware for the kernel, saved panics
  for f in "$d"/*; do
    n=${f##*/}
    case $n in '*'|kernel|boot-args.txt|BOOTARGS.TXT|previous|previous.new|next) continue ;; esac
    [ -f "$system/loader/$n" ] && continue
    cp -R "$f" "$new/" || die "could not copy $f, EFI/$1 is as it was"
  done
  for f in "$system/loader/"*.EFI; do
    [ -f "$d/${f##*/}" ] || continue
    cp "$f" "$new/" || die "could not copy $f, EFI/$1 is as it was"
  done
  fill "$new" "$system" "$args" || die "could not write $new, EFI/$1 is as it was"
  # the BIOS loader reads this name, it knows no long ones
  [ ! -f "$d/BOOTARGS.TXT" ] || cp "$new/boot-args.txt" "$new/BOOTARGS.TXT" || die "could not write $new, EFI/$1 is as it was"
  flush
  "$helper" unmount "$esp" || { drop "$new"; die "$esp is in use, EFI/$1 is as it was"; }
  "$helper" swap "/dev/r${dev#/dev/}" EFI "$1" PDNEW
  rc=$?
  "$helper" mount "$dev" "$esp" || { mounted=; die "could not mount $dev again"; }
  [ "$rc" = 0 ] && [ "$(pd_of "$d/boot-args.txt")" = "$system" ] && whole "$d" || die "EFI/$1 was not exchanged"
  drop "$new"
}

without_entries() {
  # the directory of an exchange that was cut off, the one the firmware starts is whole either way
  drop "$esp/EFI/PDNEW"
  room "$(bytes "$system/kernel" "$system/loader/"*.EFI)"
  follow_kernel
  found=
  swap_in BOOT
  swap_in PureDarwin
  [ -n "$found" ] || die "no loader with a kernel beside it on the EFI system partition, this disk starts another way"
  say "boot-args: $args"
}

if "$bless" order > /dev/null 2>&1; then
  with_entries
else
  say "no firmware variables, the new boot files take the place of the old ones"
  without_entries
fi
sync

# the generations the ESP no longer names may be collected
for l in "$roots"/*; do
  [ -L "$l" ] || continue
  g=$(readlink "$l")
  for d in "$esp/EFI/BOOT" "$pd" "$pd/previous"; do
    [ "$(pd_of "$d/boot-args.txt")" = "$g" ] && continue 2
  done
  rm -f "${l:?}"
done
cleanup
exit 0
