#!/bin/sh
# build.sh SRC OUT - the ext4 kext sources in SRC as a host program, e4h, next to OUT
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# E4H_SAN=address,undefined or thread builds it with those sanitizers.
# Needs clang and the xnu headers (XNU_HEADERS=.../Kernel.framework, XNU_SRC=src/Kernel/xnu)
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$1 out=$2
mkdir -p "$out/inc"
cat > "$out/inc/TargetConditionals.h" <<'H'
#pragma once
#define TARGET_OS_OSX 1
#define TARGET_OS_MAC 1
#define TARGET_OS_IPHONE 0
#define TARGET_OS_IOS 0
#define TARGET_OS_WATCH 0
#define TARGET_OS_TV 0
#define TARGET_OS_SIMULATOR 0
#define TARGET_OS_EMBEDDED 0
#define TARGET_OS_DRIVERKIT 0
#define TARGET_OS_BRIDGE 0
#define TARGET_OS_XR 0
#define TARGET_OS_VISION 0
#define TARGET_CPU_X86_64 1
#define TARGET_RT_64_BIT 1
#define TARGET_RT_LITTLE_ENDIAN 1
H
san=${E4H_SAN:+-fsanitize=$E4H_SAN -fno-sanitize=function}
R=$(clang -print-resource-dir)
K=$XNU_HEADERS
kcc() {
	clang -target x86_64-unknown-linux-gnu -nostdinc -isystem "$out/inc" -isystem "$R/include" \
	    -isystem "$K/Headers" -isystem "$K/PrivateHeaders" -isystem "$XNU_SRC/EXTERNAL_HEADERS" \
	    -DKERNEL -DEXT4_HOST_TEST=1 -DKERNEL_PRIVATE -DPRIVATE -D__APPLE__ -D__MACH__ -DAPPLE -DXNU_PLATFORM_MacOSX=1 \
	    $E4H_CFLAGS $san -fblocks -fno-builtin -fno-stack-protector -fno-omit-frame-pointer -g -O1 -w -I"$src" -I"$here" "$@"
}
objs=
for f in ext4_subr ext4_jbd ext4_csum ext4_data ext4_vnops ext4_vfsops ext4_xattr; do
	[ -e "$src/$f.c" ] || continue
	kcc -c "$src/$f.c" -o "$out/$f.o"; objs="$objs $out/$f.o"
done
for f in kpi loads; do
	kcc -c "$here/$f.c" -o "$out/$f.o"; objs="$objs $out/$f.o"
done
for f in host; do
	clang $san -g -O1 -Wall -c "$here/$f.c" -o "$out/$f.o"; objs="$objs $out/$f.o"
done
clang $san -g -no-pie -o "$out/e4h" $objs -lpthread
