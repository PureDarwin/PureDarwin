#!/bin/sh
# build-macos.sh - build elftrans with Xcode's clang to run on stock macOS (x86_64 or arm64), next to Apple's frameworks
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# usage: build-macos.sh OUTDIR   (from a PureDarwin checkout, or with PD_SRC set to one)
#        ARCH=arm64 build-macos.sh OUTDIR   (defaults to uname -m)
set -e
out=${1:?usage: build-macos.sh OUTDIR}
src=${PD_SRC:-$(cd "$(dirname "$0")/../../.." && pwd)}
el=$src/src/Tools/elftrans
arch=${ARCH:-$(uname -m)}
mkdir -p "$out/inc/sys" "$out/mig" "$out/obj"
for h in epoll eventfd timerfd; do
    echo "#include \"$src/src/Libraries/pd-epoll-shim/epoll.h\"" > "$out/inc/sys/$h.h"
done
sdk=$(xcrun --show-sdk-path)
(cd "$out/mig" && xcrun mig -arch "$arch" -user /dev/null -server mach_excServer.c -sheader mach_exc_server.h \
    -header mach_exc.h "$sdk/usr/include/mach/mach_exc.defs")
cc="xcrun clang -arch $arch -O2"
$cc -I"$out/mig" -w -c "$out/mig/mach_excServer.c" -o "$out/obj/mach_excServer.o"
$cc -w -c "$src/src/Libraries/pd-epoll-shim/epoll.c" -o "$out/obj/epoll.o"

if [ "$arch" = "arm64" ]; then
    for f in elftrans syscalls signals procfs procpeer events net futex fds tty process inotify sysv procnet netlink ns vdso follow; do
        $cc -DELFTRANS_HOST_MACOS -I"$out/inc" -I"$el" -I"$out/mig" -Wall \
            -c "$el/$f.c" -o "$out/obj/$f.o"
    done
    # stock macOS arm64 enforces a 4 GB __PAGEZERO and PIE; PIE Linux ELFs (ET_DYN) load above 4 GB
    $cc -o "$out/elftrans" "$out"/obj/*.o
    # also build elfaot for AArch64 ELFs (no capstone needed)
    $cc -DELFAOT_NO_X86 -I"$el" -Wall "$el/elfaot.c" -o "$out/elfaot"
    # optional: if FEX_SRC and FEX_BUILD are set, also build elftrans-x86 (x86_64 Linux ELFs on arm64 macOS via FEXCore)
    if [ -n "${FEX_SRC:-}" ] && [ -n "${FEX_BUILD:-}" ]; then
        pdpg="$src/src/Userspace/Compat/pdpolyglot"
        cxx="xcrun clang++ -arch arm64 -std=c++20 -O2 -fno-exceptions"
        mkdir -p "$out/obj-x86"
        for f in syscalls signals procfs procpeer events net futex fds tty process inotify sysv procnet netlink ns vdso follow; do
            $cc -DELFTRANS_HOST_MACOS -DELFTRANS_FEX -I"$out/inc" -I"$el" -Wall                 -c "$el/$f.c" -o "$out/obj-x86/$f.o"
        done
        $cc -I"$pdpg/fex-compat" -c "$pdpg/runtime/LinuxCompat.c" -o "$out/obj-x86/LinuxCompat.o"
        $cxx -DELFTRANS_HOST_MACOS -DELFTRANS_FEX -DARCHITECTURE_arm64=1 -DJIT_ARM64             -DFEXCORE_HAS_PRESERVE_ALL_ATTR=1 "-DFEXCORE_PRESERVE_ALL_ATTR=__attribute__((preserve_all))"             -DFEX_HAS_PRESERVE_ALL_ATTR=1 "-DFEX_PRESERVE_ALL_ATTR=__attribute__((preserve_all))"             -I"$pdpg/fex-compat" -include "$pdpg/fex-compat/pd_fex_compat.h"             -I"$out/inc" -I"$el" -I"$FEX_SRC/FEXCore/include" -I"$FEX_BUILD/include" -I"$FEX_SRC/FEXHeaderUtils"             -I"$FEX_SRC/External/fmt/include" -I"$FEX_SRC/External/unordered_dense/include" -I"$FEX_SRC/External/range-v3/include"             -I"$FEX_SRC/CodeEmitter" -I"$FEX_BUILD/generated"             -c "$el/fex_main.cpp" -o "$out/obj-x86/fex_main.o"
        $cxx -o "$out/elftrans-x86" "$out"/obj-x86/*.o "$out/obj/epoll.o"             "$FEX_BUILD/FEXCore/Source/libFEXCore.a"             "$FEX_BUILD/FEXCore/Source/libFEXCore_Base.a"             "$FEX_BUILD/FEXCore/Source/libJemallocLibs.a"             "$FEX_BUILD/External/fmt/libfmt.a"             "$FEX_BUILD/External/xxhash/cmake_unofficial/libxxhash.a"             "$FEX_BUILD/External/SoftFloat-3e/libsoftfloat_3e.a"             "$FEX_BUILD/External/cephes/libcephes_128bit.a"
    fi
else
    # capstone (x86 only, static) disassembles the Mach-O code a guest maps: CAPSTONE_SRC, built once into OUTDIR
    cs=${CAPSTONE_SRC:?CAPSTONE_SRC: a capstone 5 source tree}
    if [ ! -f "$out/capstone/libcapstone.a" ]; then
        make -C "$cs" CAPSTONE_ARCHS=x86 CAPSTONE_STATIC=yes CAPSTONE_SHARED=no CAPSTONE_DIET=yes \
            CC="xcrun clang -arch x86_64" BUILDDIR="$out/capstone" || true
        test -f "$out/capstone/libcapstone.a"
    fi
    for f in elftrans syscalls signals procfs procpeer events net futex fds tty process inotify sysv procnet netlink ns vdso follow macho; do
        $cc -DELFTRANS_HOST_MACOS -DELFTRANS_MACHO -I"$out/inc" -I"$el" -I"$out/mig" -I"$cs/include" -Wall \
            -c "$el/$f.c" -o "$out/obj/$f.o"
    done
    $cc -Wl,-pagezero_size,0x1000 -Wl,-image_base,0x100000000000 -Wl,-no_pie -Wl,-segaddr,__GUEST,0x10000 -Wl,-segaddr,__MACHO,0x100000000 \
        -o "$out/elftrans" "$out"/obj/*.o "$out/capstone/libcapstone.a"
fi
