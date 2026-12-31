#!/usr/bin/env bash
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Builds the PDPolyglot runtime for x86_64 hosts: arm64 guests on the a64x core and its x86-64 JIT.
# usage: build-a64.sh <out file>
# Expects CXX, CC, PD_CFLAGS, PD_CXXFLAGS, PD_LDFLAGS in the environment.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$1
objdir=$(mktemp -d)
for f in cpu simd simd_more fp jit_x86_64; do
  # the core as its author builds it, warnings about its own style are not ours to fix
  $CC $PD_CFLAGS -O2 -w -I"$here/a64x" -c "$here/a64x/$f.c" -o "$objdir/a64x-$f.o"
done
$CC $PD_CFLAGS -O2 -I"$here/a64x" -c "$here/a64/Stubs.c" -o "$objdir/Stubs.o"
for f in "$here"/common/*.cpp; do
  $CXX $PD_CXXFLAGS -std=c++20 -O2 -fno-exceptions -I"$here/common" -c "$f" -o "$objdir/common-$(basename "$f" .cpp).o"
done
for f in "$here"/a64/*.cpp; do
  $CXX $PD_CXXFLAGS -std=c++20 -O2 -fno-exceptions -I"$here/common" -I"$here/a64x" -c "$f" -o "$objdir/a64-$(basename "$f" .cpp).o"
done
$CXX $PD_LDFLAGS -o "$out" "$objdir"/*.o
rm -rf "$objdir"
