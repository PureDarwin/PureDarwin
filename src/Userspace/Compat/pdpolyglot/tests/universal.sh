#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Started by the kernel: a universal file runs its native half, one without it the plain arm64 half
cd "$(dirname "$0")/universal" || exit 1
bad=0
check() {
  got=$(./$1 2>&1)
  if [ "$got" = "$2" ]; then
    echo "$1: $got"
  else
    echo "$1: expected $2, got $got"
    bad=1
  fi
}
check x86_64-first x86_64
check arm64-first x86_64
check arm64-only arm64
check arm64e-first arm64
exit $bad
