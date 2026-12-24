#!/usr/bin/env bash
# publish-channel.sh - put a release stream's index where pd-update and the installer read it
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   tools/release/publish-channel.sh DIR [STREAM]     # STREAM is unstable when not given
#
# The index is the output of the Hydra job channel.STREAM (nix/channel.nix): a file per flavour naming its latest system,
# and systems, the list of all. It names systems that machines fetch the moment they read it, so it only moves when the
# cache has the whole closure of each one, signed. DIR/STREAM is a link that changes in one rename, readers get the old
# files or the new ones. When anything is missing nothing changes and the exit status is 1.
# Runs wherever DIR is served from, needs bash, curl, jq and nix, and no rights beyond writing DIR
#
# Settings, from the environment:
#   HYDRA_URL      Hydra base URL, default https://hydra.lab004.dev
#   HYDRA_PROJECT  default puredarwin
#   HYDRA_JOBSET   default ci-hydra
#   HYDRA_CURL     extra curl arguments
#   CACHE_URL      the binary cache clients use, default HYDRA_URL
#   CACHE_KEY      its public key, default the one in nix/pkgs/base/pd-update/pd-update.conf for STREAM
#   CHANNEL_OUT    the job's output path, to publish that one and not ask Hydra
set -euo pipefail

die() { echo "publish-channel: $*" >&2; exit 1; }
[ $# -ge 1 ] && [ $# -le 2 ] || { sed -n '4,5s/^# *//p' "$0" >&2; exit 2; }
dir=$1 stream=${2:-unstable}
case $stream in *[!a-z0-9.-]*|.*) die "$stream is no name for a stream" ;; esac
[ -d "$dir" ] || die "no folder $dir"
hydra=${HYDRA_URL:-https://hydra.lab004.dev}
cache=${CACHE_URL:-$hydra}
key=${CACHE_KEY:-$(awk -v s="$stream" '$1 == s { print $4 }' "$(dirname "$0")/../../nix/pkgs/base/pd-update/pd-update.conf")}
[ -n "$key" ] || die "no public key for the cache, set CACHE_KEY"
nix=(nix --extra-experimental-features nix-command)

out=${CHANNEL_OUT:-}
if [ -z "$out" ]; then
  # the newest successful build whose evaluation has nothing left to build
  job=$hydra/job/${HYDRA_PROJECT:-puredarwin}/${HYDRA_JOBSET:-ci-hydra}/channel.$stream/latest-finished
  # shellcheck disable=SC2086
  build=$(curl -fsSL ${HYDRA_CURL:-} -H 'Accept: application/json' "$job") || die "no answer from $job"
  out=$(jq -er 'select(.finished == 1 and .buildstatus == 0) | .buildoutputs.out.path' <<<"$build") ||
    die "$job has no successful build"
fi
[[ $out =~ ^/nix/store/[a-z0-9]{32}-puredarwin-channel-$stream$ ]] || die "$out is no index of $stream"

new=$dir/.$stream-$(basename "$out" | cut -c1-32)
if [ "$(readlink "$dir/$stream" 2>/dev/null)" = "$(basename "$new")" ]; then
  echo "publish-channel: $stream is at $out already"
  exit 0
fi
tmp=$(mktemp -d "$dir/.new.XXXXXX")
trap 'rm -rf "${tmp:?}"' EXIT

# read out of the cache's archive, copying the path would bring every system along
files=$("${nix[@]}" store ls --refresh --store "$cache" --recursive --json "$out" | jq -r '.entries | to_entries[] | select(.value.type == "regular") | .key')
grep -qx systems <<<"$files" || die "$out has no list of systems"
while read -r f; do
  [[ $f =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]] || die "$out has a file with an odd name"
  "${nix[@]}" store cat --store "$cache" "$out/$f" > "$tmp/$f"
done <<<"$files"

mapfile -t systems < <(cat "$tmp"/* | grep -oE '/nix/store/[a-z0-9]{32}-puredarwin-system[^[:space:]]*' | sort -u)
[ ${#systems[@]} -gt 0 ] || die "$out names no system"
for s in "${systems[@]}"; do
  # both walk the references, so a path missing anywhere in the closure is an error
  "${nix[@]}" path-info --refresh --store "$cache" --recursive "$s" > /dev/null ||
    die "$cache does not have all of $s yet, $stream stays as it is"
  "${nix[@]}" store verify --store "$cache" --recursive --no-contents --option trusted-public-keys "$key" "$s" ||
    die "$cache has parts of $s without a good signature, $stream stays as it is"
done

chmod 755 "$tmp"
chmod 644 "$tmp"/*
rm -rf "${new:?}"
mv "$tmp" "$new"
trap - EXIT
old=$(readlink "$dir/$stream" 2>/dev/null || true)
ln -sfn "$(basename "$new")" "$dir/.$stream.link"
mv -Tf "$dir/.$stream.link" "$dir/$stream"
# the files before the last ones, a reader may still be in the last
# 32 characters of hash, unstable must not match a stream named unstable-more
for d in "$dir/.$stream-"????????????????????????????????; do
  case $(basename "$d") in "$(basename "$new")"|"$old") ;; *) rm -rf "${d:?}" ;; esac
done
echo "publish-channel: $stream is now $out, ${#systems[@]} systems"
