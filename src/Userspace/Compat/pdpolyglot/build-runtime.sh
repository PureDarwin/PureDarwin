#!/usr/bin/env bash
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Builds the PDPolyglot runtime against a FEXCore build tree.
# usage: build-runtime.sh <fex source> <fex build dir> <out file>
# Expects CXX, CC, PD_CFLAGS, PD_CXXFLAGS, PD_LDFLAGS in the environment.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=$1
build=$2
out=$3
inc=(
  -I"$here/fex-compat" -include "$here/fex-compat/pd_fex_compat.h" -I"$here/common"
  -I"$src/FEXCore/include" -I"$build/include" -I"$src/FEXHeaderUtils"
  -I"$src/External/fmt/include" -I"$src/External/unordered_dense/include" -I"$src/External/range-v3/include"
  -I"$src/CodeEmitter" -I"$build/generated"
)
objdir=$(mktemp -d)
$CXX $PD_CXXFLAGS -std=c++20 -O2 -fno-exceptions -DARCHITECTURE_arm64=1 -DJIT_ARM64 -DFEXCORE_HAS_PRESERVE_ALL_ATTR=1 "-DFEXCORE_PRESERVE_ALL_ATTR=__attribute__((preserve_all))" -DFEX_HAS_PRESERVE_ALL_ATTR=1 "-DFEX_PRESERVE_ALL_ATTR=__attribute__((preserve_all))" "${inc[@]}" -c "$here/runtime/Main.cpp" -o "$objdir/Main.o"
$CXX $PD_CXXFLAGS -std=c++20 -O2 -fno-exceptions -DARCHITECTURE_arm64=1 -DJIT_ARM64 -DFEXCORE_HAS_PRESERVE_ALL_ATTR=1 "-DFEXCORE_PRESERVE_ALL_ATTR=__attribute__((preserve_all))" -DFEX_HAS_PRESERVE_ALL_ATTR=1 "-DFEX_PRESERVE_ALL_ATTR=__attribute__((preserve_all))" "${inc[@]}" -c "$here/runtime/Syscalls.cpp" -o "$objdir/Syscalls.o"
# the forwarding and loader both directions share
for f in "$here"/common/*.cpp; do
  $CXX $PD_CXXFLAGS -std=c++20 -O2 -fno-exceptions -I"$here/common" -c "$f" -o "$objdir/common-$(basename "$f" .cpp).o"
done
$CC $PD_CFLAGS -O2 -I"$here/fex-compat" -c "$here/runtime/LinuxCompat.c" -o "$objdir/LinuxCompat.o"
libs=(
  "$build/FEXCore/Source/libFEXCore.a"
  "$build/FEXCore/Source/libFEXCore_Base.a"
  "$build/FEXCore/Source/libJemallocLibs.a"
  "$build/External/fmt/libfmt.a"
  "$build/External/xxhash/cmake_unofficial/libxxhash.a"
  "$build/External/SoftFloat-3e/libsoftfloat_3e.a"
  "$build/External/cephes/libcephes_128bit.a"
)
# A page zero under 4GB asks the kernel for a 4KB map, which 4KB-aligned
# x86_64 segments and the commpage need
$CXX $PD_LDFLAGS -Wl,-pagezero_size,0x4000 -o "$out" "$objdir"/*.o "${libs[@]}"
rm -rf "$objdir"
