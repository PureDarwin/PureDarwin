#!/usr/bin/env bash
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Runs random arm64 instructions through a64x's interpreter and through qemu-aarch64 on a Linux host
# and prints which ones differ. QEMU's CPU is newer than the M1 we follow, so what M1 has not is refused.
# usage: run.sh [cases] [class...], class 0 vector and float, 1 integer, 2 loads and stores
# Expects CC, and CLANG, LLD, LLVM_MC, QEMU when they are not in PATH under their usual names.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
core=$here/../../a64x
n=${1:-100000}
shift || true
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
${CLANG:-clang} --target=aarch64-linux-gnu -O2 -w -ffreestanding -nostdlib -fno-stack-protector -mno-outline-atomics \
  -c "$here/ref.c" -o "$work/ref.o"
${LLD:-ld.lld} -static -z separate-code -o "$work/ref" "$work/ref.o"
${CC:-cc} -O2 -w -I"$core" "$here/cmp.c" "$core"/*.c "$here/../../a64/Stubs.c" -lm -lpthread -o "$work/cmp"
for class in ${@:-0 1 2}; do
  echo "class $class"
  ${QEMU:-qemu-aarch64} "$work/ref" "$class" 0 "$n" | "$work/cmp" "$class" 0 > "$work/out"
  while read -r why bytes _; do
    echo "$why $(echo "$bytes" | tr ',' ' ' | ${LLVM_MC:-llvm-mc} -disassemble -triple=aarch64 -mattr=+all 2>/dev/null | awk 'NF { print $1 }' | tail -1)"
  done < <(sort -u -k2,2 "$work/out" | awk '{ if (c[$1]++ < 400) print }') | sort | uniq -c | sort -k2,2 -k1,1rn
done
