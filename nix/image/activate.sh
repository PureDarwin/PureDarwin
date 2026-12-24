#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# activate - make this system generation the running one
# usage: activate                 on a booted system, as root (pd-update runs it)
#        activate --early         from /etc/rc.server, for the generation the loader booted, before launchd has loaded
#                                 any daemon
#        activate --boot          the same from launchd's first jobs, on a system whose rc.server did not run
#        activate --image ROOT    on an image's staged root while the image is built, no launchd
#        activate --install ROOT  as root, on a new root with this generation in its own store: a disk pdinstall fills
# the image build and pd-update both run this, so a first boot and an update leave the same files behind.
# what it manages:
#   /run/current-system          points at this generation, the system entries below reach the store through it
#   /run/activated-system        the last generation whose activation was complete. At boot the kernel points the link
#                                above at the generation it belongs to, the rest is still this one's until then
#   system entries               the directories the system shares with people (/, /usr, /usr/bin, /usr/local/*,
#                                /System, /System/Library, /Applications, /Library and the rest in $merged) are
#                                real, and each entry the generation's tree has in one is a symlink through
#                                /run/current-system/sw, so a switch moves them all at once. A link whose name
#                                the generation dropped goes. What people and programs put there is never touched
#   shared cache                 /System/Library/dyld links to the generation's dyld shared cache when it has one
#   setuid programs              the store keeps no setuid bit, so the ones in $system/setuid are root-owned copies
#                                in place of their links, /usr/bin/sudo, login and top
#   apps with a root service     launchd starts an app's service as root only from a real folder in /Applications that
#                                root alone can change (pd_role_root.c), so an app with one is a root-owned copy
#   /etc                         the files under sw/etc, copied. A file still equal to what the running
#                                generation shipped is replaced. One that differs was edited here and is kept,
#                                and when the system's version changed too it is written beside it as
#                                <name>.pd-new. Files the new generation drops go unless they were edited
#   state                        /private, /Users, /Library/Preferences and the rest in $state are the
#                                machine's: what the tree has there is made when missing, unless the running
#                                generation had it too (it was removed on purpose), nothing is replaced
#   accounts                     passwd, master.passwd, group and dslocal records the system declares are
#                                added when missing, unless the running generation had them too, nothing is
#                                changed or removed. One whose id another account here has is left out
#   modes                        the modes in $system/modes, which the store drops, set again every time
#   launchd                      system daemons whose plist or program changed are restarted, added ones
#                                loaded, removed ones unloaded, the rest keep running
#   boot files                   install-boot puts the loader, kernel collection and boot-args on the ESP first, the
#                                activation stops there if they do not fit. At boot the ESP has chosen already
# when it is cut off (a kill, a power loss): everything is made in $act/stage, which only root can enter, and renamed
# into place, so a file is the old one or the new one, with its owner and mode. $act/unfinished names the generation
# being activated and every one whose files may still be on the disk, written before the first change and removed
# after the last, and the next activation of any generation takes all of those for the system's
# who owns what:
#   the system                   every link through /run/current-system: /bin, /sbin, /usr/lib, /usr/include,
#                                /usr/share, the programs in /usr/bin, /System/Library/Frameworks, Extensions,
#                                Filesystems, SystemConfiguration, Kernels and the rest of /System/Library, the
#                                built-in apps in /Applications, /Library/Developer, KernelCollections and the
#                                firmware folders. A switch replaces them all
#   the machine and its people   everything else: other apps in /Applications, other folders in /Library and
#                                /Library/Firmware, /usr/local, /Users, /etc, /private, /var and /tmp. Activation
#                                only adds what is missing there and never replaces or removes it
set -u

system=@system@
# where this generation's own files are read
gen=$system
sw=$system/sw
root=
# image is another root than the running one, build the one of an image, whose owners are set later under fakeroot,
# fresh a new disk's, where nothing is anybody's yet and whole directories go in with one command
image=
build=
fresh=
boot=
early=
case ${1:-} in
  --image) image=1 build=1; root=${2:?usage: activate --image ROOT} ;;
  --install)
    image=1 fresh=1; root=${2:?usage: activate --install ROOT}
    # the generation is only in ROOT's store, its links are absolute
    gen=$root$system
    sw=$root$(readlink "$gen/sw")
    [ -d "$sw" ] || { echo "activate: $system is not in $root/nix/store" >&2; exit 1; } ;;
  --boot) boot=1 ;;
  --early) boot=1 early=1 ;;
esac

# the directories the system shares with people, parents before children: each is real, and every entry the
# tree has there is linked on its own (or is itself one of these)
merged="/ System System/Library usr usr/bin usr/local usr/local/bin usr/local/include
usr/local/lib usr/local/libexec usr/local/share Applications Applications/Utilities Library Library/Firmware"
# what the system keeps as state, never linked: /etc has its own rules below, the rest is the machine's
# .pd-install-media marks the install drive, pdinstall removes it from the system it installs
state="dev etc private tmp var Users boot nix run Volumes Library/Preferences Library/Logs .pd-install-media"
# the programs the store cannot keep setuid, "path mode" per line, and the ones the running generation had
setuid_list=$gen/setuid
# the account databases, merged by name and skipped by the /etc copy
accounts="passwd master.passwd group"

say() { echo "activate: $*"; }
# something could not be done, the rest goes on and the activation stays unfinished
failed=0
fail() { say "$*"; failed=1; }
# a new file's data must be on the disk before a rename puts it in place
# (sync only starts the writes)
flush() { [ -n "$image" ] || "$sw/usr/libexec/pdupdatehelper" flush / || sync; }

act=$root/nix/var/pd-activate
stage=$act/stage
work=$act/work
mkdir -p "$act" && chmod 700 "$act" || exit 1
if ! mkdir "$act/lock" 2>/dev/null; then
  pid=$(cat "$act/lock/pid" 2>/dev/null)
  if [ -z "$boot" ] && [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
    say "another activation is running, process $pid"
    exit 1
  fi
fi
mkdir -p "$act/lock" && echo $$ > "$act/lock/pid" || exit 1
trap 'rm -rf "$stage" "$work" "$act/lock"; rmdir "$act" 2>/dev/null' EXIT
trap 'exit 1' INT TERM
# the terminal it was started from may go away with a daemon it restarts
trap '' HUP
# a killed activation may have left what it replaced here, see settle
flush
rm -rf "$stage" "$work"
mkdir -p "$stage" "$work" || exit 1

# olds are the generations whose files may be here: the running one, and after an activation that was cut off the
# ones it names. The first is the last one that was complete. Empty while an image is built
olds=
running=
last=
if [ -z "$image" ]; then
  running=$(readlink "$root/run/current-system" 2>/dev/null || true)
  case $running in /nix/store/*) ;; *) running=$(readlink -f "$root/run/current-system" 2>/dev/null || true) ;; esac
  # the kernel may have moved the running link at boot, the files are still the last activated one's
  last=$(readlink "$root/run/activated-system" 2>/dev/null) || last=$running
  # before anything here changes, so a full ESP leaves the running system as it was
  if [ -z "$boot" ] && [ -x "$system/install-boot" ]; then
    "$system/install-boot" || { say "the boot files could not be installed, nothing was activated"; exit 1; }
  fi
  if [ -s "$act/unfinished" ]; then
    say "the activation of $(sed -n 's/^to //p' "$act/unfinished") was cut off"
    olds=$(sed -n 's/^from //p' "$act/unfinished"; sed -n 's/^to //p' "$act/unfinished")
  elif [ "$last" = "$system" ] && [ "$running" = "$system" ]; then
    say "$system is already running, applying it again"
  fi
  olds=$(printf '%s\n' $olds $last $running | awk 'NF && !seen[$0]++')
  { echo "to $system"; for g in $olds; do echo "from $g"; done; } > "$work/unfinished"
  # a full disk leaves this short, and without it nobody would finish what follows
  [ "$(cat "$work/unfinished")" = "$(echo "to $system"; for g in $olds; do echo "from $g"; done)" ] ||
    { say "no room on the disk, nothing was activated"; exit 1; }
  # the store paths a download just added go to the disk with it
  flush
  mv -f "$work/unfinished" "$act/" || exit 1
  flush
fi
old=$(printf '%s\n' $olds | head -n 1)
old_sw=${old:+$old/sw}

# two paths hold the same thing: equal symlinks, or regular files with equal contents
same() {
  if [ -L "$1" ] || [ -L "$2" ]; then
    [ -L "$1" ] && [ -L "$2" ] && [ "$(readlink "$1")" = "$(readlink "$2")" ]
  else
    [ -f "$1" ] && [ -f "$2" ] && cmp -s "$1" "$2"
  fi
}

# set_aside: $aside is an empty directory for something replaced
asides=0
set_aside() {
  asides=$((asides + 1))
  aside=$stage/old/$asides
  mkdir -p "$aside" || { fail "could not make $aside"; return 1; }
}

# place FILE DIR: rename the staged FILE to its name in DIR. Moving into a directory is one rename, which never
# follows a link that has the name. A directory can't be renamed over, it goes aside right before. What was there
# is kept until settle
place() {
  to=${2%/}/${1##*/}
  if { [ -d "$to" ] && [ ! -L "$to" ]; } || { [ -d "$1" ] && [ ! -L "$1" ] && [ -L "$to" ]; }; then
    set_aside && mv -f "$to" "$aside/" || { fail "could not move $to away"; return 1; }
    mv -f "$1" "$2/" || { mv -f "$aside/${1##*/}" "$2/"; fail "could not put $to in place"; return 1; }
    return 0
  fi
  [ -n "$image" ] || [ ! -f "$to" ] || [ -L "$to" ] || { set_aside && ln "$to" "$aside/"; }
  mv -f "$1" "$2/" || { fail "could not put $to in place"; return 1; }
}

# take_away PATH: remove PATH whole, a tree removed in place could be left half there
take_away() {
  set_aside && mv -f "$1" "$aside/" || fail "could not remove $1"
}

# settle: the renames go to the disk before what they replaced is deleted. ext4 may give the blocks of a deleted
# file to a new one before the deletion is in the journal, and a power loss would bring the old name back over them
settle() {
  [ -d "$stage/old" ] || return 0
  flush
  rm -rf "$stage/old"
}

# new_stage NAME: $new is a path called NAME in an empty staging directory of its own
staged=0
new_stage() {
  staged=$((staged + 1))
  mkdir "$stage/$staged" || { fail "could not make $stage/$staged"; return 1; }
  new=$stage/$staged/$1
}

# files wait here, so that one flush does for all of them, commit renames them into place
queue() { printf '%s\n%s\n' "$1" "$2" >> "$work/queue" || fail "could not note $2/${1##*/}, is the disk full?"; }
commit() {
  [ -s "$work/queue" ] || { settle; return 0; }
  flush
  while IFS= read -r qf && IFS= read -r qd; do
    place "$qf" "$qd"
    rmdir "${qf%/*}" 2>/dev/null
  done < "$work/queue"
  rm -f "$work/queue"
  settle
}

# table_mode PATH: the mode $system/modes has for PATH
table_mode() {
  [ -f "$gen/modes" ] || return 0
  while read -r mp mm mo; do
    case $mp in ''|'#'*) continue ;; esac
    # shellcheck disable=SC2254
    case $1 in $mp) echo "$mm"; return ;; esac
  done < "$gen/modes"
}

# install_file SRC PATH [NAME]: PATH (or NAME beside it) becomes a copy of SRC. A file already there keeps its
# mode, a new one gets the one in the table, or the store's with the owner's write bit back
install_file() {
  dst=$root/$2
  dir=${dst%/*}
  name=${3:-${dst##*/}}
  mkdir -p "$dir" && new_stage "$name" || return 1
  if [ -L "$1" ]; then
    ln -s "$(readlink "$1")" "$new"
  elif [ -f "$dir/$name" ] && [ ! -L "$dir/$name" ]; then
    cp -p "$dir/$name" "$new" && cat "$1" > "$new"
  else
    m=$(table_mode "$2")
    cp "$1" "$new" && chmod "${m:-u+w}" "$new"
  fi || { fail "could not copy $1"; return 1; }
  queue "$new" "$dir"
}

# the label of a launchd plist, from its file name when plutil can't read it
plist_label() {
  l=$(plutil -extract Label raw "$1" 2>/dev/null || true)
  [ -n "$l" ] || l=$(sed -n '/<key>Label<\/key>/{n;s/.*<string>\(.*\)<\/string>.*/\1/p;q;}' "$1")
  [ -n "$l" ] || l=$(basename "$1" .plist)
  echo "$l"
}

# the program a plist runs, Program or the first ProgramArguments entry
plist_program() {
  p=$(plutil -extract Program raw "$1" 2>/dev/null || true)
  [ -n "$p" ] || p=$(plutil -extract ProgramArguments.0 raw "$1" 2>/dev/null || true)
  [ -n "$p" ] || p=$(awk '/<key>Program(Arguments)?<\/key>/{f=1;next} f&&/<string>/{sub(/.*<string>/,"");sub(/<\/string>.*/,"");print;exit}' "$1")
  echo "$p"
}

# --- system entries: functions, the linking itself runs below

# in WORDS NAME: NAME is one of the space-separated WORDS
in_list() {
  case " $(echo $1) " in *" $2 "*) return 0 ;; esac
  return 1
}

# the mode a setuid program gets, empty when PATH is none, from the list FILE
setuid_mode() {
  [ -f "$1" ] || return 0
  awk -v p="$2" '!/^[ \t]*#/ && $1 == p { print $2; exit }' "$1"
}

# role_app PATH: PATH is an app with an XPC service that asks launchd to run it as root
role_app() {
  case $1 in *.app) grep -q _RoleAccount "$1"/Contents/XPCServices/*.xpc/Contents/Info.plist 2>/dev/null ;; *) return 1 ;; esac
}

# managed PATH: an entry activation made, which it may replace: a link into the store or through
# /run/current-system, or the copy of a setuid program or an app with a root service one of $olds had
managed() {
  if [ -L "$root/$1" ]; then
    case $(readlink "$root/$1") in /run/current-system/*|/nix/store/*) return 0 ;; esac
    return 1
  fi
  for g in $olds; do
    if [ -d "$root/$1" ]; then
      role_app "$g/sw/$1" && diff -rq "$g/sw/$1" "$root/$1" > /dev/null 2>&1 && return 0
    elif [ -f "$root/$1" ]; then
      [ -n "$(setuid_mode "$g/setuid" "$1")" ] && cmp -s "$g/sw/$1" "$root/$1" && return 0
    fi
  done
  return 1
}

# real_dir DIR: DIR a real directory. In place of the whole-tree link an older generation made comes one that
# has the links already
real_dir() {
  rd=$root/${1#/}
  if [ -L "$rd" ]; then
    if [ -z "$image" ] && ! managed "${1#/}"; then
      say "$1 is a link activation did not make, its entries are left as they are"
      return 1
    fi
    new_stage "${1##*/}" && mkdir "$new" || return 1
    (cd "$sw/${1#/}" && ls -A) > "$work/whole"
    while IFS= read -r e; do
      ln -s "/run/current-system/sw/${1#/}/$e" "$new/$e"
    done < "$work/whole"
    place "$new" "${rd%/*}"
    return
  elif [ -e "$rd" ] && [ ! -d "$rd" ]; then
    say "$1 is not a directory, its entries are left as they are"
    return 1
  fi
  mkdir -p "$rd"
}

# setuid_copy PATH MODE: a root-owned copy of the program in place of its link
setuid_copy() {
  if [ -f "$root/$1" ] && [ ! -L "$root/$1" ] && cmp -s "$sw/$1" "$root/$1" &&
    { [ -n "$build" ] || [ -n "$(find "$root/$1" -user 0 -group 0 -perm "$2")" ]; }; then
    return 0
  elif [ -e "$root/$1" ] && [ -z "$image" ] && ! managed "$1" && ! cmp -s "$sw/$1" "$root/$1"; then
    say "/$1 was put there by hand, left as it is"
    return 0
  fi
  # the program itself, even when the tree holds it as a link. The image's ownership step sets owner and mode
  # under fakeroot
  new_stage "${1##*/}" && cp -L "$sw/$1" "$new" &&
    if [ -n "$build" ]; then chmod u+w "$new"; else chown 0:0 "$new" && chmod "$2" "$new"; fi ||
    { fail "could not copy /$1"; return 1; }
  queue "$new" "$root/${1%/*}"
}

# app_copy PATH: a root-owned copy of the app in place of its link
app_copy() {
  if [ -d "$root/$1" ] && [ ! -L "$root/$1" ] && diff -rq "$sw/$1" "$root/$1" > /dev/null 2>&1; then
    [ -n "$build" ] || chown -R 0:0 "$root/$1" || fail "could not set the owner of /$1"
    return 0
  elif [ -e "$root/$1" ] && [ -z "$image" ] && ! managed "$1"; then
    say "/$1 was put there by hand, left as it is"
    return 0
  fi
  new_stage "${1##*/}" && cp -R "$sw/$1" "$new" && chmod -R u+w,go-w "$new" &&
    { [ -n "$build" ] || chown -R 0:0 "$new"; } || { fail "could not copy /$1"; return 1; }
  queue "$new" "$root/${1%/*}"
}

# link_entry PATH [TARGET]: PATH a symlink through /run/current-system/sw, or to TARGET
link_entry() {
  want=${2:-/run/current-system/sw/$1}
  cur=$root/$1
  [ -L "$cur" ] && [ "$(readlink "$cur")" = "$want" ] && return 0
  if [ -z "$image" ] && { [ -e "$cur" ] || [ -L "$cur" ]; } && ! managed "$1"; then
    say "/$1 is not the system's, left as it is"
    return 0
  fi
  new_stage "${1##*/}" && ln -s "$want" "$new" || { fail "could not link /$1"; return 1; }
  queue "$new" "$(dirname "$cur")"
}

# link_system: every merged directory real, every system entry in them linked or a setuid copy, and the
# links whose names the generation dropped removed
link_system() {
  for d in $merged; do
    rel=${d#/}
    [ -d "$sw/$rel" ] || continue
    real_dir "/$rel" || continue
    (cd "$sw/$rel" && ls -A) > "$work/entries" || { fail "could not list /$rel, is the disk full?"; continue; }
    while IFS= read -r e; do
      p=${rel:+$rel/}$e
      if in_list "$merged" "$p" || in_list "$state" "$p"; then
        continue
      fi
      mode=$(setuid_mode "$setuid_list" "$p")
      if [ -n "$mode" ]; then
        setuid_copy "$p" "$mode"
      elif role_app "$sw/$p"; then
        app_copy "$p"
      elif [ -n "$fresh" ]; then
        printf '/run/current-system/sw/%s\0' "$p" >> "$work/links"
      else
        link_entry "$p"
      fi
    done < "$work/entries"
    if [ -s "$work/links" ]; then
      # shellcheck disable=SC2016
      xargs -0 sh -c 'd=$1; shift; ln -sfn "$@" "$d"' _ "$root/$rel" < "$work/links" || fail "could not link what is in /$rel"
      rm -f "$work/links"
    fi
    # links whose names the generation dropped
    (cd "$root/${rel:-.}" && ls -A) > "$work/present"
    while IFS= read -r e; do
      p=${rel:+$rel/}$e
      [ -e "$sw/$p" ] || [ -L "$sw/$p" ] && continue
      if [ -L "$root/$p" ]; then
        [ "$(readlink "$root/$p")" = "/run/current-system/sw/$p" ] && rm -f "$root/$p"
      elif [ -n "$olds" ] && managed "$p"; then
        take_away "$root/$p"
      fi
    done < "$work/present"
  done
  link_cache
  commit
}

# link_cache: /System/Library/dyld is the generation's shared cache. dyld maps it once a boot, and
# its DyldCache leaves a mapped cache that is not the one on disk, so another cache takes effect at the next one
link_cache() {
  if [ -d "$system/dyld" ] || [ -L "$gen/dyld" ]; then
    [ -d "$root/System/Library" ] && [ ! -L "$root/System/Library" ] && link_entry System/Library/dyld /run/current-system/dyld
    if [ -n "$running" ] && [ "$(readlink -f "$running/dyld" 2>/dev/null)" != "$(readlink -f "$system/dyld")" ]; then
      say "the shared cache changed, programs started before the next boot load their libraries from disk"
    fi
  elif [ "$(readlink "$root/System/Library/dyld" 2>/dev/null)" = /run/current-system/dyld ]; then
    rm -f "$root/System/Library/dyld"
  fi
}

# --- state: what the machine keeps, made from the generation's tree where it is missing

# account_uid NAME: from /etc/passwd or the account's record, which people's accounts have alone
account_uid() {
  id=$(awk -F: -v n="$1" '$1 == n { print $3; exit }' "$root/etc/passwd" 2>/dev/null)
  [ -n "$id" ] || id=$(awk '/<key>/ { k = /<key>uid</ } k && /<string>/ { gsub(/[^0-9]/, ""); print; exit }' \
    "$root/$ds/nodes/Default/users/$1.plist" 2>/dev/null)
  echo "$id"
}

# seed PATH: each directory, file and link under the tree's PATH that is missing here is made, unless the
# running generation had it too, then it was removed here on purpose. A new account's home is made this way
seed() {
  [ -e "$sw/$1" ] || [ -L "$sw/$1" ] || return 0
  if [ -n "$fresh" ]; then
    # var and tmp are links, and toybox chmod would give what they point at the link's own 777
    { tar -C "$sw" -cf - "$1" | tar -C "$root" -xpf - && chown -hR 0:0 "$root/$1" &&
      { [ -L "$root/$1" ] || chmod -R u+w "$root/$1"; }; } || fail "could not add /$1"
    return
  fi
  # find lists a directory before what it holds
  (cd "$sw" && find "$1" \( -type d -o -type f -o -type l \)) > "$work/seed" || fail "could not list /$1"
  while IFS= read -r p; do
    # the account records are account_files' to add
    case $p in "$ds"/*) continue ;; esac
    [ -e "$root/$p" ] || [ -L "$root/$p" ] && continue
    [ -d "$root/$(dirname "$p")" ] || continue
    [ -n "$old" ] && { [ -e "$old_sw/$p" ] || [ -L "$old_sw/$p" ]; } && continue
    new_stage "${p##*/}" || return 1
    if [ -L "$sw/$p" ]; then
      ln -s "$(readlink "$sw/$p")" "$new"
    elif [ -d "$sw/$p" ]; then
      mkdir "$new"
    else
      cp "$sw/$p" "$new" && chmod u+w "$new"
    fi || { fail "could not add /$p"; continue; }
    m=
    [ -n "$image" ] || m=$(table_mode "$p")
    [ -z "$m" ] || [ -L "$new" ] || chmod "$m" "$new"
    # a home belongs to its account, the image's ownership step does it under fakeroot
    case $p in
      Users/*)
        u=${p#Users/}
        u=${u%%/*}
        uid=$(account_uid "$u")
        [ -n "$build" ] || [ -z "$uid" ] || chown -h "$uid:20" "$new" ;;
    esac
    # what a directory holds is looked at with it in place, only files have data to wait for
    if [ -d "$new" ] && [ ! -L "$new" ]; then place "$new" "$(dirname "$root/$p")"; else queue "$new" "$(dirname "$root/$p")"; fi
    [ -n "$image" ] || say "added /$p"
  done < "$work/seed"
}

seed_state() {
  for s in $state; do
    case $s in etc|nix|run|Volumes) continue ;; esac
    seed "$s"
  done
  if [ -n "$fresh" ]; then
    # a home belongs to its account
    for h in "$root"/Users/*; do
      uid=$(account_uid "${h##*/}")
      [ -z "$uid" ] || chown -hR "$uid:20" "$h"
    done
  fi
  commit
}

# apply_modes: the modes in $system/modes, which the store dropped, on the paths that are here
apply_modes() {
  [ -f "$gen/modes" ] || return 0
  # a path may be a glob. From inside the root, whose own name can have spaces
  (
    cd "${root:-/}" || exit 1
    while read -r mp mm mo; do
      case $mp in ''|'#'*) continue ;; esac
      for f in ./$mp; do
        [ -e "$f" ] && [ ! -L "$f" ] || continue
        chmod "$mm" "$f"
        # owners in an image are set under fakeroot by its ownership step
        [ -z "${mo:-}" ] || [ -n "$build" ] || chown "$mo" "$f"
      done
    done
  ) < "$gen/modes"
}

# --- launchd: which system daemons change, worked out before anything moves
dd=System/Library/LaunchDaemons
# what launchd may have loaded: after a boot only the generation it booted
ran=${boot:+$running}
ran=${ran:-$olds}
: > "$work/stop"
: > "$work/start"
later=
if [ -z "$image$early" ] && [ -n "$ran" ]; then
  for g in $ran; do
    { ls "$g/sw/$dd" 2>/dev/null; ls "$sw/$dd" 2>/dev/null; } | grep '\.plist$' | sort -u > "$work/plists"
    while read -r n; do
      # the job that finishes an activation at boot does not stop itself
      [ "$n" = org.puredarwin.pd-update.plist ] && continue
      o=$g/sw/$dd/$n
      w=$sw/$dd/$n
      if [ ! -e "$w" ]; then
        echo "$o" >> "$work/stop"
      elif [ ! -e "$o" ]; then
        echo "$n" >> "$work/start"
      elif ! cmp -s "$o" "$w"; then
        echo "$o" >> "$work/stop"
        echo "$n" >> "$work/start"
      else
        # the plists name stable paths, so a daemon whose program changed has the same plist
        p=$(plist_program "$w")
        case $p in
          /*) if { [ -e "$g/sw$p" ] || [ -e "$sw$p" ]; } && ! cmp -s "$g/sw$p" "$sw$p"; then
                echo "$o" >> "$work/stop"
                echo "$n" >> "$work/start"
              fi ;;
        esac
      fi
    done < "$work/plists"
  done
  # a person's session, with what they have open and maybe the shell this runs in, does not end for an update. And
  # the auxiliary KC pdkext loads belongs to the next kernel, not to this one
  for j in argon dbus displaymode pdkext sshd getty; do
    grep -q "[.]$j[.]plist\$" "$work/stop" || continue
    later="$later $j"
    for f in stop start; do
      grep -v "[.]$j[.]plist\$" "$work/$f" > "$work/$f.new"
      cat "$work/$f.new" > "$work/$f"
    done
  done
  while read -r o; do
    l=$(plist_label "$o")
    if launchctl list "$l" > /dev/null 2>&1; then
      say "stopping $l"
      launchctl unload "$o" 2>/dev/null || launchctl remove "$l" || true
    fi
  done < "$work/stop"
fi

# --- /etc
kept=0
# shipped PATH CUR: CUR is PATH as one of $olds shipped it
shipped() {
  for g in $olds; do same "$g/sw/$1" "$2" && return 0; done
  return 1
}

etc_files() {
  (cd "$sw/etc" && find . \( -type f -o -type l \) | sed 's|^\./||' | sort) > "$work/etc" ||
    fail "could not list /etc, is the disk full?"
  : > "$work/etc-done"
  while read -r f; do
    in_list "$accounts" "$f" && continue
    file=$sw/etc/$f
    cur=$root/etc/$f
    if same "$file" "$cur"; then
      rm -f "$cur.pd-new"
    elif { [ ! -e "$cur" ] && [ ! -L "$cur" ]; } || shipped "etc/$f" "$cur"; then
      install_file "$file" "etc/$f" && echo "$cur.pd-new" >> "$work/etc-done"
    elif [ -n "$old" ] && same "$old_sw/etc/$f" "$file"; then
      # edited here, and the system did not change it either. A .pd-new can be the cut-off generation's
      if { [ -e "$cur.pd-new" ] || [ -L "$cur.pd-new" ]; } && ! same "$file" "$cur.pd-new" && shipped "etc/$f" "$cur.pd-new"; then
        install_file "$file" "etc/$f" "${f##*/}.pd-new"
      fi
    else
      same "$file" "$cur.pd-new" || install_file "$file" "etc/$f" "${f##*/}.pd-new"
      say "/etc/$f was changed here, kept, the system's version is /etc/$f.pd-new"
      kept=$((kept + 1))
    fi
  done < "$work/etc"
  commit
  while IFS= read -r f; do rm -f "$f"; done < "$work/etc-done"
  # files a generation here shipped and this one does not
  for g in $olds; do
    (cd "$g/sw/etc" && find . \( -type f -o -type l \) | sed 's|^\./||')
  done | sort -u > "$work/etc-old"
  while read -r f; do
    [ -e "$sw/etc/$f" ] || [ -L "$sw/etc/$f" ] && continue
    in_list "$accounts" "$f" && continue
    # the copy an older generation left beside an edited file, there is no system version any more
    [ -e "$root/etc/$f.pd-new" ] && shipped "etc/$f" "$root/etc/$f.pd-new" && rm -f "$root/etc/${f:?}.pd-new"
    if shipped "etc/$f" "$root/etc/$f"; then
      take_away "$root/etc/$f"
    elif [ -e "$root/etc/$f" ]; then
      say "/etc/$f is no longer the system's, kept as it was changed here"
    fi
  done < "$work/etc-old"
  settle
}

# --- package receipts: what the system says it contains, in /var, where new files are only added. One a generation
# here shipped follows the system, an installer's own stay
receipt_dir=private/var/db/receipts
receipts() {
  { echo "$sw"; for g in $olds; do echo "$g/sw"; done; } | while read -r t; do
    (cd "$t/$receipt_dir" 2>/dev/null && find . -type f | sed 's|^\./||')
  done | sort -u > "$work/receipts"
  while read -r f; do
    cur=$root/$receipt_dir/$f
    same "$sw/$receipt_dir/$f" "$cur" && continue
    # a missing one comes back, a cut-off update may have taken it away
    [ ! -e "$cur" ] || shipped "$receipt_dir/$f" "$cur" || continue
    if [ -f "$sw/$receipt_dir/$f" ]; then install_file "$sw/$receipt_dir/$f" "$receipt_dir/$f"; else rm -f "${cur:?}"; fi
  done < "$work/receipts"
  commit
}

# an id that another account here has is not given out twice, its files would belong to both. The names left out are
# noted, so the next generation tries them again
left_out=$root/private/var/db/pd-update/accounts-left-out
id_owner() {
  awk -F: -v n="$2" -v i="$3" '$3 == i && $1 != n { print $1; exit }' "$1" 2>/dev/null
}
# id_free FILE NAME ID GID: nobody but the system's own accounts has the ids, says who does otherwise
id_free() {
  [ -z "$image" ] || return 0
  case $1 in
    */group) o=$(id_owner "$root/etc/group" "$2" "$3") kind=group i=$3 ;;
    *) o=$(id_owner "$root/etc/passwd" "$2" "$3") kind=user i=$3
      [ -n "$o" ] || o=$(id_owner "$root/$ds/nodes/Default/users.passwd" "$2" "$3")
      # its group belongs to somebody else, then it would be a member there
      if [ -z "$o" ] && own=$(awk -F: -v i="$4" '$3 == i { print $1; exit }' "$sw/etc/group") && [ -n "$own" ]; then
        o=$(id_owner "$root/etc/group" "$own" "$4") kind=group i=$4
      fi ;;
  esac
  [ -n "$o" ] || return 0
  cut -d: -f1 "$sw/etc/passwd" "$sw/etc/group" 2>/dev/null | grep -qxF -e "$o" && return 0
  grep -qxF -e "$2" "$work/left-out" 2>/dev/null && return 1
  why="the system account $2 was left out, the $kind $o has its id $i here"
  say "$why. What needs $2 stays off until $o has another id and an update has added $2"
  echo "activate: $why, what needs $2 stays off" >> "$root/var/log/pd-boot.log"
  echo "$2" >> "$work/left-out" || fail "could not note that $2 was left out"
  return 1
}

# --- accounts: what the system declares is added, nothing here is changed or removed, and what the last complete
# generation had too was removed on purpose. A default account must not come back with its first password
merge_names() {
  [ -f "$sw/$1" ] || return 0
  [ -f "$root/$1" ] || { install_file "$sw/$1" "$1"; return; }
  new_stage "${1##*/}" && cp -p "$root/$1" "$new" || { fail "could not copy /$1"; return 1; }
  # a last line without its newline
  [ -z "$(tail -c 1 "$new")" ] || echo >> "$new"
  added=
  while IFS= read -r line; do
    name=${line%%:*}
    case $name in ''|'#'*) continue ;; esac
    cut -d: -f1 "$root/$1" | grep -qxF -e "$name" && continue
    [ -n "$old" ] && cut -d: -f1 "$old_sw/$1" 2>/dev/null | grep -qxF -e "$name" &&
      ! grep -qxF -e "$name" "$left_out" 2>/dev/null && continue
    id_free "$1" "$name" "$(echo "$line" | cut -d: -f3)" "$(echo "$line" | cut -d: -f4)" || continue
    printf '%s\n' "$line" >> "$new" || { fail "could not add $name to /$1"; return 1; }
    added="$added $name"
  done < "$sw/$1"
  [ -n "$added" ] || return 0
  queue "$new" "$(dirname "$root/$1")"
  say "added$added to /$1"
}

ds=private/var/db/dslocal
# the lock pda_lock in pdaccounts.c takes, dscl, Settings and the login window change accounts under it. A flock on
# this shell's own open file, so it is gone when the shell is, however that happens
lock_accounts() {
  [ -z "$image" ] || return 0
  node=$root/$ds/nodes/Default
  mkdir -p "$node"
  [ -f "$node/.lock" ] || (umask 077 && : >> "$node/.lock")
  exec 9>> "$node/.lock" && "$sw/usr/libexec/pdupdatehelper" lock 9 60 && return 0
  exec 9>&-
  fail "the accounts are being changed by something else, the new ones were not added"
  return 1
}

account_files() {
  lock_accounts || return 0
  for f in $accounts; do
    merge_names "etc/$f"
  done
  if [ -d "$sw/$ds" ]; then
    (cd "$sw/$ds" && find . -type f | sed 's|^\./||' | sort) > "$work/ds"
    while read -r f; do
      case $f in *.passwd) merge_names "$ds/$f"; continue ;; esac
      [ -e "$root/$ds/$f" ] || { [ -n "$old" ] && [ -e "$old_sw/$ds/$f" ]; } && continue
      install_file "$sw/$ds/$f" "$ds/$f" && [ -z "$image" ] && say "added /$ds/$f"
    done < "$work/ds"
  fi
  commit
  [ -z "$image" ] || return 0
  if [ -s "$work/left-out" ]; then
    mkdir -p "${left_out%/*}" && cat "$work/left-out" > "$left_out" || fail "could not note the accounts left out"
  else
    rm -f "$left_out"
  fi
  exec 9>&-
}

# --- the generation itself
mkdir -p "$root/run" "$root/nix/var/nix/gcroots"
new_stage current-system && ln -s "$system" "$new" && place "$new" "$root/run" || exit 1
for l in current-system activated-system; do
  new_stage $l && ln -s "/run/$l" "$new" && place "$new" "$root/nix/var/nix/gcroots"
done
flush

link_system
# before the homes, which belong to their accounts
account_files
seed_state
receipts
etc_files
apply_modes

# --- launchd: start what changed or is new
if [ -z "$image$early" ]; then
  sort -u "$work/start" > "$work/starts"
  while read -r n; do
    l=$(plist_label "$sw/$dd/$n")
    launchctl list "$l" > /dev/null 2>&1 && continue
    say "starting $l"
    launchctl load "/$dd/$n" || say "launchctl load /$dd/$n failed"
  done < "$work/starts"
  if [ -n "$running" ]; then
    da=System/Library/LaunchAgents
    for n in $( { ls "$running/sw/$da" 2>/dev/null; ls "$sw/$da" 2>/dev/null; } | sort -u); do
      same "$running/sw/$da/$n" "$sw/$da/$n" || say "launch agent $n changed, it takes effect at the next login"
    done
  fi
fi
[ -z "$later" ] || say "changed, it takes effect at the next boot:$later"
[ "$kept" = 0 ] || say "$kept file(s) in /etc kept, compare them with their .pd-new"
flush
if [ "$failed" != 0 ]; then
  say "not everything could be done, pd-update finish tries again"
  exit 1
fi
new_stage activated-system && ln -s "$system" "$new" && place "$new" "$root/run" || exit 1
flush
rm -f "$act/unfinished"
flush
exit 0
