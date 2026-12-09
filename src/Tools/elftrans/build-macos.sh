#!/bin/sh
# build-macos.sh - build elftrans with Xcode's clang to run on stock macOS (x86-64), next to Apple's frameworks
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# usage: build-macos.sh OUTDIR   (from a PureDarwin checkout, or with PD_SRC set to one)
#
# How it differs from the PureDarwin build (nix/pkgs/apple/elftrans.nix), ELFTRANS_HOST_MACOS:
#
# TLS. PureDarwin's kernel has a machdep call that writes FS base; stock macOS has none, and uses GS for its own
# TSD. A 64-bit macOS task can still own an LDT (i386_set_ldt), and loading %fs with a selector for a data
# descriptor gives FS that descriptor's base, which survives context switches and sigreturn. So set_fs_base
# makes one descriptor per guest thread at the guest thread pointer. The base is 32 bits, so elftrans gives
# its __GUEST window above 1 GB back at start, and thread stacks (where glibc and musl put TLS) and small
# mappings land there first-fit, below 4 GB, while large ones go above 64 GB. Guest code needs no rewriting.
#
# pdlinux (Darwin programs on a Linux host) runs on top: Syscall User Dispatch is emulated (prctl 59, SIGSYS
# with Linux's siginfo), the syscall instructions of Mach-O code the guest maps are turned into traps when
# mapped (macho.c, capstone), and ARCH_SET_GS is honoured by switching GS base (machdep call 3) on the way into
# and out of the guest, so libSystem's TSD is intact for elftrans's own code. __MACHO reserves 4 GB to 64 GB for
# the Mach-O images pdlinux loads at their link addresses.
#
# eventfd. Without PDEventFD's /dev/eventfd, eventfds are the socket pair fallback in events.c: everything but
# passing one over SCM_RIGHTS works.
#
# epoll, timerfd and eventfd's headers come from pd-epoll-shim, the MIG server from Xcode's mig. The guest
# programs (hello-*) are built with elfaot on Linux, see elftrans.nix.
set -e
out=${1:?usage: build-macos.sh OUTDIR}
src=${PD_SRC:-$(cd "$(dirname "$0")/../../.." && pwd)}
el=$src/src/Tools/elftrans
mkdir -p "$out/inc/sys" "$out/mig" "$out/obj"
for h in epoll eventfd timerfd; do
    echo "#include \"$src/src/Libraries/pd-epoll-shim/epoll.h\"" > "$out/inc/sys/$h.h"
done
sdk=$(xcrun --show-sdk-path)
(cd "$out/mig" && xcrun mig -arch x86_64 -user /dev/null -server mach_excServer.c -sheader mach_exc_server.h \
    -header mach_exc.h "$sdk/usr/include/mach/mach_exc.defs")
cc="xcrun clang -arch x86_64 -O2"
# capstone (x86 only, static) disassembles the Mach-O code a guest maps: CAPSTONE_SRC, built once into OUTDIR. The diet
# build has no mnemonic or operand text, which macho.c never reads: formatting it was a quarter of an app's launch
cs=${CAPSTONE_SRC:?CAPSTONE_SRC: a capstone 5 source tree}
if [ ! -f "$out/capstone/libcapstone.a" ]; then
    make -C "$cs" CAPSTONE_ARCHS=x86 CAPSTONE_STATIC=yes CAPSTONE_SHARED=no CAPSTONE_DIET=yes CC="xcrun clang -arch x86_64" \
        BUILDDIR="$out/capstone" || true
    # the library is all that is wanted, the cstool step after it may fail without harm
    test -f "$out/capstone/libcapstone.a"
fi
for f in elftrans syscalls signals procfs procpeer events net macho; do
    $cc -DELFTRANS_HOST_MACOS -DELFTRANS_MACHO -I"$out/inc" -I"$el" -I"$out/mig" -I"$cs/include" -Wall \
        -c "$el/$f.c" -o "$out/obj/$f.o"
done
$cc -I"$out/mig" -w -c "$out/mig/mach_excServer.c" -o "$out/obj/mach_excServer.o"
$cc -w -c "$src/src/Libraries/pd-epoll-shim/epoll.c" -o "$out/obj/epoll.o"
# the same layout as on PureDarwin: page zero of one page, the image high, __GUEST holding the low 4 GB, and
# here __MACHO holding 4 GB to 64 GB for the Mach-O programs pdlinux loads
$cc -Wl,-pagezero_size,0x1000 -Wl,-image_base,0x100000000000 -Wl,-no_pie -Wl,-segaddr,__GUEST,0x10000 -Wl,-segaddr,__MACHO,0x100000000 \
    -o "$out/elftrans" "$out"/obj/*.o "$out/capstone/libcapstone.a"
