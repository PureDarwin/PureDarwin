# stage.sh - the root the image's filesystem is made from: a writable copy of the system tree with the modes the
# store dropped, or for the store layout an empty root that the system's activation (store.sh) fills
# shellcheck shell=bash

staging="$PWD/root-staging"
if [ -n "$PD_NIX_STORE" ]; then
  mkdir -p "$staging"
else
  cp -a "$PD_SYSTEM_TREE" "$staging"
  # the store strips write bits and special modes: u+w gives back the staged 644 and 755, the rest is set again
  chmod -R u+w "$staging"
  while read -r path mode owner; do
    case $path in ''|'#'*) continue ;; esac
    # a path may be a glob, owners are set under fakeroot by ownership.sh
    for f in $staging/$path; do
      if [ -e "$f" ] && [ ! -L "$f" ]; then chmod "$mode" "$f"; fi
    done
  done < "$PD_MODES"
fi
