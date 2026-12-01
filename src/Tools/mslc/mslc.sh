#!/bin/sh
# mslc.sh - MSL source to AIR through clang, the mslc plugin and airify
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# mslc IN.metal -o OUT.metallib [-e ENTRY] [-S OUT.ll] [-D NAME[=V]]... [-I DIR]... [-include F]: MSL source to AIR for air2spv, through
# clang (C++ for OpenCL, the mslc plugin, PD's metal_stdlib) and airify. CLANG, PLUGIN, AIRIFY from the environment
# without -e the output is an MTLB library of every entry, with -e the one function blob air2spv reads
set -e
here=${0%/*}
in= out= entry= ll=
remaining=$#
# Keep forwarded Clang arguments in the positional parameters after the unread options.
while [ "$remaining" -gt 0 ]; do
  option=$1
  shift
  remaining=$((remaining - 1))
  case $option in
    -o|-e|-S|-D|-I|-include)
      if [ "$remaining" -eq 0 ]; then
        echo "mslc: $option requires an argument" >&2
        exit 2
      fi
      case $option in
        -o) out=$1 ;;
        -e) entry=$1 ;;
        -S) ll=$1 ;;
        *) set -- "$@" "$option" "$1" ;;
      esac
      shift
      remaining=$((remaining - 1)) ;;
    -D*|-I*) set -- "$@" "$option" ;;
    *) in=$option ;;
  esac
done
[ -n "$in" ] && [ -n "$out" ] || { echo "usage: mslc IN.metal -o OUT.metallib [-e ENTRY] [-S OUT.ll] [-D N=V]" >&2; exit 2; }
# the source is compiled from a rewritten copy, so its own directory is searched for its quoted includes
case $in in */*) source_dir=${in%/*} ;; *) source_dir=. ;; esac
# shared headers test __METAL_VERSION__ to tell shader code from host code, mslc reports Metal 3.1
set -- "$@" -iquote "$source_dir" -D__METAL_VERSION__=310 -D__METAL_MACOS__
inc=${MSLC_INCLUDE:-$here/include}
[ -d "$inc" ] || inc=/usr/share/mslc/include
# the PureDarwin install, when the environment names nothing
: "${CLANG:=/usr/libexec/mslc-clang}" "${PLUGIN:=/usr/lib/mslc-plugin.dylib}" "${AIRIFY:=/usr/libexec/mslc-airify}"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/mslc.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT

# [[threadgroup(n)]] would expand the threadgroup address space macro,
# constexpr sampler takes the literal sampler type, which converts to sampler where one is used
sed -E -e 's/\[\[[[:space:]]*threadgroup[[:space:]]*\(/[[threadgroup_buffer(/g' \
  -e 's/constexpr([[:space:]]+)(metal::)?sampler([[:space:]])/constexpr\1::metal::__pd_csampler\3/g' "$in" > "$tmp/in.metal"
"$CLANG" -x clcpp -cl-std=clc++2021 -cl-no-stdinc -target spirv64 -Xclang -cl-ext=-cl_khr_fp64,-__opencl_c_fp64 \
  -cl-fast-relaxed-math -ffp-contract=off -fplugin="$PLUGIN" -I"$inc" "$@" -O0 -Xclang -disable-O0-optnone \
  -S -emit-llvm -Wno-ignored-attributes -Wno-unknown-attributes -Wno-unused-command-line-argument \
  -Wno-duplicate-decl-specifier "$tmp/in.metal" -o "$tmp/front.ll"
if [ -n "$entry" ]; then
  "$AIRIFY" "$tmp/front.ll" -m "$out" -e "$entry" ${ll:+-S "$ll"}
else
  "$AIRIFY" "$tmp/front.ll" -L "$out" ${ll:+-S "$ll"}
fi
