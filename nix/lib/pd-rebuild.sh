#!/bin/bash
# pd-rebuild - rebuild one framework in place from its dev bundle with the image's clang and ld, dev only
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# pd-rebuild NAME [-j N] [--clean] [--no-install]   compile what changed, link, back up the installed binary, swap in the new one
# pd-rebuild NAME --restore                         put the backed-up binary back
# pd-rebuild --list                                 the frameworks with a dev bundle

set -u
top=/usr/local/pd-dev
usage() { sed -n '4,6s/^# //p' "$0" >&2; exit 2; }

[ $# -ge 1 ] || usage
if [ "$1" = --list ]; then
  for b in "$top"/*/build.sh; do [ -e "$b" ] && basename "$(dirname "$b")"; done
  exit 0
fi

name=$1; shift
bundle=$top/$name
[ -f "$bundle/build.sh" ] || { echo "pd-rebuild: no dev bundle for $name in $top" >&2; exit 1; }
jobs=$(sysctl -n hw.ncpu 2>/dev/null || echo 2)
restore= clean= install=1
while [ $# -gt 0 ]; do
  case $1 in
    -j) jobs=$2; shift ;;
    --restore) restore=1 ;;
    --clean) clean=1 ;;
    --no-install) install= ;;
    *) usage ;;
  esac
  shift
done

{ read -r target; read -r built; } < "$bundle/install"
backup=$target.pd-rebuild-orig
sudo=; [ "$(id -u)" = 0 ] || sudo="sudo -n"

swap() {
  $sudo cp "$1" "$target.pd-rebuild-new" && $sudo mv -f "$target.pd-rebuild-new" "$target"
}

if [ -n "$restore" ]; then
  [ -f "$backup" ] || { echo "pd-rebuild: no backup at $backup" >&2; exit 1; }
  swap "$backup" && $sudo rm -f "$backup" && echo "pd-rebuild: restored $target"
  exit
fi

# the bundle tree belongs to root in the image, hand it to the one building (the image's chown takes no -R)
if [ ! -w "$bundle/src" ]; then
  $sudo find "$bundle" -exec chown "$(id -u):$(id -g)" {} + && $sudo chmod -R u+w "$bundle" || exit 1
fi
[ -n "$clean" ] && find "$bundle/src" -name '*.o' -o -name '*.o.d' | xargs rm -f

# an object is stale when it is missing or anything its last compile read is newer
stale() {
  [ -e "$1" ] && [ -e "$1.d" ] || return 0
  local f
  for f in $(sed -e 's/\\$//' -e 's/^[^:]*://' "$1.d"); do
    [ "$f" -nt "$1" ] && return 0
  done
  return 1
}

failed=$(mktemp)
compiled=0
cc1() {
  local obj=$1 src=$2; shift 2
  stale "$obj" || return 0
  compiled=$((compiled + 1))
  while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n; done
  mkdir -p "$(dirname "$obj")"
  { "$@" -MD -MF "$obj.d" 2> "$obj.log" || { echo "$obj $src" >> "$failed"; rm -f "$obj"; }; } &
}
cc_wait() {
  wait
  echo "pd-rebuild: $compiled compiled"
  if [ -s "$failed" ]; then
    while read -r obj src; do
      echo "  FAILED $src"
      grep -m4 'error:' "$obj.log" | sed 's/^/    /'
    done < "$failed"
    return 1
  fi
}

(cd "$bundle/src" && . "$bundle/prepare.sh") || exit 1
. "$bundle/build.sh" || { echo "pd-rebuild: $name did not build" >&2; rm -f "$failed"; exit 1; }
rm -f "$failed"
[ -f "$built" ] || { echo "pd-rebuild: the link left no $built" >&2; exit 1; }
echo "pd-rebuild: built $built"
[ -n "$install" ] || exit 0

[ -f "$backup" ] || $sudo cp -p "$target" "$backup" || exit 1
swap "$built" && echo "pd-rebuild: installed $target, the original is in $backup (pd-rebuild $name --restore)"
