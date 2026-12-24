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
# constexpr sampler takes the literal sampler type, which converts to sampler where one is used,
# boolN x = e; goes through boolN(e) as a short or char compare gives a mask of its own lane width
# vec<bool, N> is that mask type too
# static_cast<float2>(v) and an indented float2 v(a, b); go through the float2(...) constructor macros
# unsuffixed float literals get an f: clang still makes them double inside a template instantiation
sed -E -e 's/\[\[[[:space:]]*threadgroup[[:space:]]*\(/[[threadgroup_buffer(/g' \
  -e 's/(\[\[[[:space:]]*user\([^)]*\))[[:space:]]+(flat|center_perspective|center_no_perspective|centroid_perspective|centroid_no_perspective|sample_perspective|sample_no_perspective)([[:space:]]*\]\])/\1, \2\3/g' \
  -e 's/constexpr([[:space:]]+)(metal::)?sampler([[:space:]])/constexpr\1::metal::__pd_csampler\3/g' \
  -e 's/(^|[^[:alnum:]_])(bool[234])([[:space:]]+[[:alpha:]_][[:alnum:]_]*[[:space:]]*=[[:space:]]*)([^{;][^;]*);/\1\2\3\2(\4);/' \
  -e 's/(^|[^[:alnum:]_])vec<[[:space:]]*bool[[:space:]]*,/\1vec<int,/g' \
  -e 's/static_cast<[[:space:]]*((u?(char|short|int|long)|float|half|bool)[234])[[:space:]]*>[[:space:]]*\(/\1(/g' \
  -e 's/^([[:space:]]+)((u?(char|short|int|long)|float|half|bool)[234])[[:space:]]+([[:alpha:]_][[:alnum:]_]*)\(([^;]*)\);[[:space:]]*$/\1\2 \5 = \2(\6);/' \
  -e ':f' -e 's/(^|[^[:alnum:]_.])([0-9]+\.[0-9]*|\.[0-9]+)([eE][-+]?[0-9]+)?([^[:alnum:]_.]|$)/\1\2\3f\4/' -e 'tf' \
  "$in" > "$tmp/in.metal"
# the Steam overlay's shader names metal's types without an include
grep -q '#[[:space:]]*include[[:space:]]*<metal_' "$tmp/in.metal" || set -- -include "$inc/metal_stdlib" "$@"
front() {
  "$CLANG" -x clcpp -cl-std=clc++2021 -cl-no-stdinc -target spirv64 -Xclang -cl-ext=-cl_khr_fp64,-__opencl_c_fp64 \
    -cl-fast-relaxed-math -cl-single-precision-constant -ffp-contract=off -fplugin="$PLUGIN" -I"$inc" "$@" -O0 \
    -Xclang -disable-O0-optnone -S -emit-llvm -Wno-ignored-attributes -Wno-unknown-attributes \
    -Wno-unused-command-line-argument -Wno-duplicate-decl-specifier -fdiagnostics-print-source-range-info \
    -fno-crash-diagnostics "$tmp/in.metal" -o "$tmp/front.ll" 2> "$tmp/err"
}
# OpenCL rejects a vector op with a scalar of higher rank (int4 / uint), MSL converts the scalar to the element
# type: the scalar operands clang names are wrapped in __pd_sw() and the source compiled once more
if ! front "$@"; then
  grep -q "error: scalar operand type has greater rank" "$tmp/err" || { cat "$tmp/err" >&2; exit 1; }
  awk -v src="$tmp/in.metal" '
    FNR == NR {
      if ($0 !~ /error: scalar operand type has greater rank/ || index($0, src ":") != 1) next
      r = substr($0, length(src) + 2)
      n = split(r, part, /[{}]/)
      if (n < 4) next
      # the vector side is named first when its type is followed by its vector description
      v = index($0, " (vector of"); a = index($0, " and ")
      k = (v && v < a) ? part[4] : part[2]
      split(k, ab, "-"); split(ab[1], s, ":"); split(ab[2], e, ":")
      if (s[1] != e[1] || (s[1] SUBSEP s[2]) in seen) next
      seen[s[1], s[2]] = 1
      cnt[s[1]]++; c0[s[1], cnt[s[1]]] = s[2]; c1[s[1], cnt[s[1]]] = e[2]
      next
    }
    FNR in cnt {
      # right to left so earlier columns stay valid
      for (i = 1; i <= cnt[FNR]; i++) for (j = i + 1; j <= cnt[FNR]; j++) if (c0[FNR, j] > c0[FNR, i]) {
        t = c0[FNR, i]; c0[FNR, i] = c0[FNR, j]; c0[FNR, j] = t; t = c1[FNR, i]; c1[FNR, i] = c1[FNR, j]; c1[FNR, j] = t
      }
      for (i = 1; i <= cnt[FNR]; i++)
        $0 = substr($0, 1, c0[FNR, i] - 1) "::metal::__pd_sw(" substr($0, c0[FNR, i], c1[FNR, i] - c0[FNR, i]) ")" substr($0, c1[FNR, i])
    }
    { print }' "$tmp/err" "$tmp/in.metal" > "$tmp/in2.metal"
  mv "$tmp/in2.metal" "$tmp/in.metal"
  front "$@" || { cat "$tmp/err" >&2; exit 1; }
fi
cat "$tmp/err" >&2
if [ -n "$entry" ]; then
  "$AIRIFY" "$tmp/front.ll" -m "$out" -e "$entry" ${ll:+-S "$ll"}
else
  "$AIRIFY" "$tmp/front.ll" -L "$out" ${ll:+-S "$ll"}
fi
