#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pd-update - switch the running system to another generation, and back
# usage: pd-update switch [--from STORE] [STORE-PATH]   the stream's latest system, or the one named
#        pd-update rollback [GENERATION]                the previous generation, or the one numbered
#        pd-update boot [--from STORE] STORE-PATH|GENERATION   the default for the next boot, not activated now
#        pd-update list                                 the generations
#        pd-update channel [NAME]                       the release stream this system follows, or set it
#        pd-update gc [--keep N]                        remove all but the newest N generations (3), the running and
#                                                       booted ones and the one rollback goes to, then what nothing uses
#        pd-update finish                               the rest of a switch that was cut off, the boot does this too
#        pd-update systems                              the systems the stream offers: name, arch, path, bytes, title
#        pd-update check [--from STORE] SYSTEM          whether a system, named or a path, can be had with good
#                                                       signatures: its path, the bytes it takes and to download
#        pd-update fetch --root DIR [--from STORE] SYSTEM   into the store under DIR, a disk pdinstall fills
#        pd-update version
# a system is a store path holding sw/ (the tree), kernel, loader, activate, install-boot, channel and flavour. The streams, their indexes and
# binary caches are listed in /etc/pd-update.conf
set -u

version=@version@
profile=/nix/var/nix/profiles/system
conf=${PD_UPDATE_CONF:-/etc/pd-update.conf}
state=/var/db/pd-update
# what activate keeps while it runs
act=/nix/var/pd-activate
# a network that went away is an error after a minute or two, not after nix's 25
net_options="--option connect-timeout 15 --option stalled-download-timeout 60 --option download-attempts 3"

die() { echo "pd-update: $*" >&2; exit 1; }
say() { echo "pd-update: $*"; }
running() { readlink /run/current-system; }
# the generation the loader booted, named in the boot args, empty when they name none
booted() { sysctl -n kern.bootargs 2>/dev/null | tr ' ' '\n' | sed -n 's/^pd_system=//p' | tail -n 1; }

# the system whose activation was cut off, empty when none was
unfinished() { sed -n 's/^to //p' "$act/unfinished" 2>/dev/null; }
# the newest generation of the system PATH, empty when it has none
number_of() {
  for l in "$profile"-*-link; do
    [ "$(readlink "$l")" = "$1" ] || continue
    l=${l#"$profile"-}
    echo "${l%-link}"
  done | sort -n | tail -n 1
}

need_root() { [ "$(id -u)" = 0 ] || die "$1 needs root"; }

# an install drive is sized to the one system on it
not_on_media() { [ ! -f /.pd-install-media ] || die "this is an install drive, it does not update itself, make a new one"; }

# one pd-update at a time changes the ESP, the profile and the running system
only_one() {
  mkdir -p "$state"
  exec 8>> "$state/lock"
  /usr/libexec/pdupdatehelper lock 8 "${1:-0}" || die "another pd-update is running"
}

# the generation number the profile points at
gen_now() { readlink "$profile" | sed 's/^system-\(.*\)-link$/\1/'; }
# the one before the profile's, as nix-env --rollback picks it
gen_before() {
  for l in "$profile"-*-link; do l=${l#"$profile"-}; echo "${l%-link}"; done | sort -n |
    awk -v c="$(gen_now)" '$1 < c { p = $1 } END { print p }'
}
# whether the system PATH was tried at a boot and never came up, install-boot --confirm keeps the list
did_not_start() { grep -qxF "$1" "$state/boot-failed" 2>/dev/null; }
# the store path of generation N of the profile
gen_path() {
  [ -L "$profile-$1-link" ] || die "no generation $1"
  readlink -f "$profile-$1-link"
}

# the stream: chosen here with pd-update channel, else the one the running system was built for
channel() {
  if [ -s "$state/channel" ]; then cat "$state/channel"
  elif [ -s "$(running)/channel" ]; then cat "$(running)/channel"
  else echo unstable
  fi
}

# conf_field STREAM N: the stream's Nth field, 2 index, 3 binary cache, 4 its public key
conf_field() {
  [ -r "$conf" ] || die "no $conf"
  awk -v s="$1" -v n="$2" '!/^[ \t]*#/ && $1 == s { print $n; exit }' "$conf"
}

# read_index NAME: the stream's file for a flavour, or systems, the list of them all
read_index() {
  c=$(channel)
  index=$(conf_field "$c" 2)
  [ -n "$index" ] || die "stream $c is not in $conf"
  url=$(echo "$index" | sed "s|%f|$1|g")
  # nix fetches it, it has the only http client every system carries. With a cache of its own, from the usual one it
  # would give an old copy when there is no network
  # a server that takes the request and says nothing is given up on, sooner than for a system's files
  tmp=$(mktemp -d /tmp/pd-update.XXXXXX) || die "could not make a temporary folder"
  # shellcheck disable=SC2086
  body=$(XDG_CACHE_HOME=$tmp nix eval --raw --impure $net_options \
    --option stalled-download-timeout 30 --option download-attempts 2 \
    --expr "builtins.readFile (builtins.fetchurl \"$url\")" 2>&1)
  rc=$?
  rm -rf "${tmp:?}"
  [ "$rc" = 0 ] || die "could not read $url: $body"
  printf '%s\n' "$body"
}

# the latest system of this machine's stream and flavour: the first puredarwin-system store path in its index,
# a text file naming one, or any page that names it (a Hydra build page)
latest() {
  flavour=$(cat "$(running)/flavour" 2>/dev/null || echo default)
  body=$(read_index "$flavour") || exit 1
  p=$(printf '%s\n' "$body" | grep -o '/nix/store/[a-z0-9]\{32\}-puredarwin-system[^"<[:space:]]*' | head -n 1)
  [ -n "$p" ] || die "stream $(channel) names no system for $flavour"
  echo "$p"
}

# the stream's systems for this processor, "name arch path bytes title" per line as nix/channel.nix writes them
cmd_systems() {
  body=$(read_index systems) || exit 1
  printf '%s\n' "$body" | awk -v a="$(uname -m)" '
    $2 == a && $3 ~ /^\/nix\/store\/[a-z0-9]+-puredarwin-system/ && $4 ~ /^[0-9]+$/ { gsub(/[^ -~]/, ""); print; n++ }
    END { exit n == 0 }' || die "stream $(channel) offers no system for $(uname -m)"
}

# the store path of a system given by name or as a path
system_path() {
  case $1 in
    /nix/store/*) echo "$1" ;;
    *)
      list=$(cmd_systems) || exit 1
      p=$(printf '%s\n' "$list" | awk -v n="$1" '$1 == n { print $3; exit }')
      [ -n "$p" ] || die "stream $(channel) offers no system $1, it has: $(printf '%s\n' "$list" | awk '{ printf "%s ", $1 }')"
      echo "$p" ;;
  esac
}

# the generation's boot files onto the ESP before the profile moves, so a full ESP changes nothing. What boots next
# is the new kernel or the one before it, and each names the system it belongs to
install_boot() {
  [ -x "$1/install-boot" ] ||
    die "$1 is from before systems carried their kernel, its boot entry in the firmware's menu starts it whole"
  # a full disk would stop the activation half way, after the boot files are changed
  free=$(df -k / | awk 'NR == 2 { print $4 }')
  [ "${free:-0}" -ge 32768 ] ||
    die "the disk has $((${free:-0} / 1024)) MB free and a switch needs 32, nothing was changed, pd-update gc makes room"
  "$1/install-boot" || die "$1 was not made the boot default, the profile and the running system are unchanged"
}

# where systems come from: --from or the stream's cache, and the stream's key
source_of() {
  c=$(channel)
  sub=$(conf_field "$c" 3)
  key=$(conf_field "$c" 4)
  from=${from:-$sub}
}

# the system into the store from --from, the stream's cache, or a substituter, checked against the stream's key.
# With $root into the store under it, which nix checks the same way
root=
fetch() {
  # one that is here already, a generation switched back to, needs no network
  nix-store ${root:+--store "local?root=$root"} --check-validity "$1" 2>/dev/null && [ -x "$root$1/activate" ] && return 0
  source_of
  if [ -n "$from" ]; then
    # shellcheck disable=SC2086
    nix copy $net_options ${key:+--option extra-trusted-public-keys "$key"} ${root:+--to "local?root=$root"} \
      --from "$from" "$1" || die "could not copy $1 from $from"
  elif [ -n "$root" ]; then
    die "stream $c has no binary cache in $conf"
  else
    nix-store --realise "$1" > /dev/null || die "could not fetch $1"
  fi
  [ -x "$root$1/activate" ] || die "$1 is not a PureDarwin system, it has no activate"
}

# check [--from STORE] SYSTEM: asks the cache for every path's signature and size, so that an installer knows before
# it erases anything. What is fetched later is checked again
cmd_check() {
  from=
  [ "${1:-}" = --from ] && { from=${2:?--from needs a store or URL}; shift 2; }
  [ $# -eq 1 ] || die "usage: pd-update check [--from STORE] SYSTEM"
  path=$(system_path "$1") || exit 1
  source_of
  [ -n "$from" ] || die "stream $c has no binary cache in $conf"
  # shellcheck disable=SC2086
  info=$(nix path-info $net_options --refresh --store "$from" --recursive --json "$path" 2>&1) ||
    die "$from does not have $path: $info"
  # shellcheck disable=SC2086
  out=$(nix store verify $net_options --store "$from" --recursive --no-contents \
    ${key:+--option extra-trusted-public-keys "$key"} "$path" 2>&1) ||
    die "the signatures of $path are not good: $(printf '%s\n' "$out" | grep -v '^checking' | tail -n 3)"
  total() { printf '%s\n' "$info" | grep -o "\"$1\": *[0-9]*" | awk '{ sub(/.*:/, ""); t += $0 } END { printf "%.0f", t }'; }
  echo "$path $(total narSize) $(total downloadSize)"
}

cmd_fetch() {
  need_root fetch
  from=
  while [ $# -gt 0 ]; do
    case $1 in
      --from) from=${2:?--from needs a store or URL}; shift 2 ;;
      --root) root=${2:?--root needs a folder}; shift 2 ;;
      -*) die "unknown option $1" ;;
      *) break ;;
    esac
  done
  { [ $# -eq 1 ] && [ -d "$root" ]; } || die "usage: pd-update fetch --root DIR [--from STORE] SYSTEM"
  path=$(system_path "$1") || exit 1
  fetch "$path"
  echo "$path"
}

activate() {
  [ -x "$1/activate" ] || die "$1 is not a PureDarwin system, it has no activate"
  "$1/activate" || die "the activation of $1 did not finish, pd-update finish does the rest"
}

# finish [--boot]: at boot nothing is said when there is nothing to do, and no activation is running yet
cmd_finish() {
  need_root finish
  boot=
  [ "${1:-}" = --boot ] && { boot=--boot; rm -rf /nix/var/pd-activate/lock; }
  only_one 5
  u=$(unfinished)
  if [ -z "$u" ]; then
    [ -n "$boot" ] || say "nothing to finish"
    return 0
  fi
  # after a boot it is the kernel that decides, rc.server has seen to it already where there is one
  b=$(booted)
  [ -n "$boot" ] && [ -n "$b" ] && u=$b
  [ -x "$u/activate" ] || u=$(running)
  say "finishing the switch to $u"
  "$u/activate" $boot || die "the activation of $u did not finish"
}

cmd_switch() {
  need_root switch
  not_on_media
  from=
  while [ $# -gt 0 ]; do
    case $1 in
      --from) from=${2:?--from needs a store or URL}; shift 2 ;;
      -*) die "unknown option $1" ;;
      *) break ;;
    esac
  done
  if [ $# -gt 0 ]; then
    path=$1
  else
    path=$(latest) || exit 1
    say "stream $(channel): $path"
    did_not_start "$path" && die "$path did not start when it was tried, pd-update switch $path tries it again"
    # a stream moves on, back is for rollback or a path given by hand
    n=$(number_of "$path")
    [ "$path" = "$(running)" ] || [ -z "$n" ] || [ "$n" -ge "$(gen_now)" ] ||
      die "$path is generation $n here, older than the present one, pd-update switch $path goes back to it"
  fi
  case $path in /nix/store/*) ;; *) die "$path is not a store path" ;; esac
  only_one
  u=$(unfinished)
  if [ "$path" = "$(running)" ] && [ -z "$u" ]; then
    # pd-update boot may have made another one the default
    install_boot "$path"
    [ "$path" = "$(readlink -f "$profile")" ] || nix-env -p "$profile" --set "$path" || die "could not set $profile"
    say "already running $path"
    exit 0
  fi
  if [ "$path" = "$u" ] && nix-store --check-validity "$path" 2>/dev/null; then
    say "finishing the switch to $path"
  else
    fetch "$path"
  fi
  install_boot "$path"
  nix-env -p "$profile" --set "$path" || die "could not set $profile"
  say "generation $(gen_now): $path"
  activate "$path"
  # nix hard-links equal files as it adds them, but the generation the image came with was not added by nix
  if [ ! -e "$state/optimised" ]; then
    say "hard-linking the files the generations share, once"
    nix-store --optimise && mkdir -p "$state" && : > "$state/optimised"
  fi
}

# the profile is back at an older generation than one still running or on the disk: a rollback was cut off, another
# step back would go too far
rolling_back() {
  for g in $(running) $(sed -n 's/^from //p' "$act/unfinished" 2>/dev/null); do
    n=$(number_of "$g")
    [ -n "$n" ] && [ "$n" -gt "$(gen_now)" ] && return 0
  done
  return 1
}

cmd_rollback() {
  need_root rollback
  # it started before, so install-boot leaves a panic on the screen
  export PD_ROLLBACK=1
  only_one
  if [ $# -gt 0 ]; then
    n=$1
  elif rolling_back; then
    n=$(gen_now)
    say "finishing the rollback that was cut off"
  else
    n=$(gen_before)
    [ -n "$n" ] || die "no generation before this one"
  fi
  path=$(gen_path "$n") || exit 1
  install_boot "$path"
  nix-env -p "$profile" --switch-generation "$n" || die "no generation $n"
  say "generation $n: $path"
  activate "$path"
}

# the default for the next boot, on the ESP and in the profile, the running system stays as it is
cmd_boot() {
  need_root boot
  not_on_media
  from=
  while [ $# -gt 0 ]; do
    case $1 in
      --from) from=${2:?--from needs a store or URL}; shift 2 ;;
      -*) die "unknown option $1" ;;
      *) break ;;
    esac
  done
  [ $# -eq 1 ] || die "usage: pd-update boot STORE-PATH|GENERATION"
  only_one
  case $1 in
    /nix/store/*)
      path=$1
      fetch "$path"
      install_boot "$path"
      nix-env -p "$profile" --set "$path" || die "could not set $profile"
      ;;
    *[!0-9]*|'') die "$1 is neither a store path nor a generation number" ;;
    *)
      path=$(gen_path "$1") || exit 1
      install_boot "$path"
      nix-env -p "$profile" --switch-generation "$1" || die "no generation $1"
      ;;
  esac
  say "generation $(gen_now): $path, it starts at the next boot"
}

cmd_list() {
  cur=$(gen_now)
  run=$(running)
  u=$(unfinished)
  for l in "$profile"-*-link; do
    [ -L "$l" ] || continue
    n=${l#"$profile"-}
    n=${n%-link}
    p=$(readlink "$l")
    mark=
    [ "$n" = "$cur" ] && mark=" (profile)"
    [ "$p" = "$run" ] && mark="$mark (running)"
    [ "$p" = "$u" ] && mark="$mark (unfinished)"
    did_not_start "$p" && mark="$mark (did not start)"
    echo "$n $(cat "$p/puredarwin-version" 2>/dev/null) $(cat "$p/channel" 2>/dev/null) $p$mark"
  done | sort -n
}

cmd_gc() {
  need_root gc
  keep=3
  while [ $# -gt 0 ]; do
    case $1 in
      --keep) keep=${2:?--keep needs a number}; shift 2 ;;
      *) die "unknown option $1" ;;
    esac
  done
  case $keep in ''|*[!0-9]*) die "--keep needs a number" ;; esac
  # an unfinished activation needs the generations it came from
  if [ -n "$(unfinished)" ]; then cmd_finish; else only_one; fi
  run=$(running)
  boot=$(booted)
  cur=$(gen_now)
  prev=$(gen_before)
  old=
  i=0
  for n in $(for l in "$profile"-*-link; do [ -L "$l" ] || continue; l=${l#"$profile"-}; echo "${l%-link}"; done | sort -rn); do
    i=$((i + 1))
    p=$(readlink "$profile-$n-link")
    if [ "$i" -le "$keep" ] || [ "$n" = "$cur" ] || [ "$n" = "$prev" ] || [ "$p" = "$run" ] || [ "$p" = "$boot" ]; then
      continue
    fi
    old="$old $n"
  done
  if [ -n "$old" ]; then
    # shellcheck disable=SC2086
    nix-env -p "$profile" --delete-generations $old || die "could not remove generations$old"
    say "removed generations$old"
  else
    say "no generation to remove"
  fi
  # the generations the ESP names have roots of their own, install-boot makes and removes them
  nix-store --gc || die "the store's garbage collection failed"
}

cmd_channel() {
  if [ $# -eq 0 ]; then
    channel
    return
  fi
  need_root "setting the stream"
  [ -n "$(conf_field "$1" 2)" ] || die "no stream $1, $conf lists: $(awk '!/^[ \t]*#/ && NF { printf "%s ", $1 }' "$conf")"
  mkdir -p "$state"
  echo "$1" > "$state/channel"
  say "following $1"
}

case ${1:-} in
  switch) shift; cmd_switch "$@" ;;
  rollback) shift; cmd_rollback "$@" ;;
  list) cmd_list ;;
  channel) shift; cmd_channel "$@" ;;
  gc) shift; cmd_gc "$@" ;;
  boot) shift; cmd_boot "$@" ;;
  finish) shift; cmd_finish "$@" ;;
  systems) cmd_systems ;;
  check) shift; cmd_check "$@" ;;
  fetch) shift; cmd_fetch "$@" ;;
  version|--version) echo "pd-update $version" ;;
  *) sed -n 's/^#  *\(usage: \)\{0,1\}\(pd-update [a-z].*\)/\2/p' "$0" >&2; exit 2 ;;
esac
