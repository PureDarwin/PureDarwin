# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, libSystem
, appleSdk
, nativeMigcom
, binutils
, elfaot
, elfaotDarwin
, pkgsMusl
, pkgsi686Linux
, pkgsCross
}:

let
  isArm64 = lib.hasPrefix "arm64-" targetTriple;
  cc = "${darwinCrossToolchain}/bin/${targetTriple}-clang";
  migArch = if isArm64 then "arm64" else "x86_64";
  arm64Gnu = pkgsCross.aarch64-multiplatform;
  # empty on an arm64 machine, where this is the native compiler
  prefix = arm64Gnu.stdenv.cc.targetPrefix;
  guestMuslCc = if isArm64 then "${arm64Gnu.stdenv.cc}/bin/${prefix}cc" else "${pkgsMusl.stdenv.cc}/bin/cc";
  guestAs = if isArm64 then "${arm64Gnu.stdenv.cc.bintools.bintools_bin}/bin/${prefix}as" else "as";
  # 32-bit x86 programs, for the x86_64 kernel alone
  compat32 = lib.optionalString (!isArm64) "compat32 compat32_calls";
  # their test programs need a 32-bit x86 compiler, which only an x86 build machine has
  tests32 = !isArm64 && stdenv.buildPlatform.isx86;
  musl32Cc = "REALGCC=${pkgsi686Linux.stdenv.cc}/bin/cc ${pkgsi686Linux.musl.dev}/bin/musl-gcc -msse2 -O1 -static -fno-pie -no-pie";
  guestLd = if isArm64 then "${arm64Gnu.stdenv.cc.bintools.bintools_bin}/bin/${prefix}ld" else "ld";
in
stdenv.mkDerivation {
  pname = "puredarwin-elftrans";
  version = "0.1";
  dontUnpack = true;
  nativeBuildInputs = [ binutils elfaot ];

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    # the EXC_SYSCALL fallback's server, for syscalls no converted site covers
    mkdir -p mig
    MIGCC="${cc}" MIGCOM="${nativeMigcom}/bin/migcom" SDKROOT="$DARWIN_SDK_ROOT" \
      bash ${../../../tools/mig/mig.sh} -novouchers -arch ${migArch} -isysroot "$DARWIN_SDK_ROOT" \
      -I$DARWIN_SDK_ROOT/usr/include -user /dev/null -server mig/mach_excServer.c -sheader mig/mach_exc_server.h \
      -header mig/mach_exc.h "$DARWIN_SDK_ROOT/usr/include/mach/mach_exc.defs"

    for f in elftrans syscalls signals procfs procpeer events net futex fds tty process inotify sysv procnet netlink ns vdso follow ${compat32}; do
      ${cc} -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 \
        -I${libSystem}/usr/include -I${../../../src/Tools/elftrans} -Imig \
        -O2 -Wall -Wextra \
        -c ${../../../src/Tools/elftrans}/$f.c -o $f.o
    done
    ${cc} -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 \
      -I${libSystem}/usr/include -Imig -O2 -w -c mig/mach_excServer.c -o mach_excServer.o

    ${if isArm64 then ''
    # arm64 PureDarwin: 64 KB pagezero triggers a 4 KB VM map so both non-PIE (0x400000) and PIE ELFs load
    ${cc} -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-pagezero_size,0x10000 -Wl,-image_base,0x100000000 \
      -o elftrans elftrans.o syscalls.o signals.o procfs.o procpeer.o events.o net.o futex.o fds.o tty.o process.o inotify.o sysv.o procnet.o netlink.o ns.o vdso.o follow.o mach_excServer.o -lSystem

    ${guestAs} ${../../../src/Tools/elftrans/hello-linux-arm64.S} -o hello-linux.o
    ${guestLd} -pie --no-dynamic-linker -nostdlib -e _start -o hello-static hello-linux.o
    elfaot hello-static hello-linux

    ${guestAs} ${../../../src/Tools/elftrans/hello-jit-arm64.S} -o hello-jit.o
    ${guestLd} -pie --no-dynamic-linker -nostdlib -e _start -o jit-static hello-jit.o
    elfaot jit-static hello-jit

    # static PIE glibc programs on AArch64 (works on both PureDarwin arm64 and stock macOS arm64)
    ${guestMuslCc} -D_GNU_SOURCE -O1 -static-pie -L${arm64Gnu.glibc.static}/lib \
      ${../../../src/Tools/elftrans}/hello-musl-threads.c -o musl-threads-static
    elfaot musl-threads-static hello-musl-threads
    for t in signals abort syscalls process proc net vdso; do
      ${guestMuslCc} -D_GNU_SOURCE -O1 -static-pie -L${arm64Gnu.glibc.static}/lib \
        ${../../../src/Tools/elftrans}/hello-$t.c -o $t-static
      elfaot $t-static hello-$t
    done
    '' else ''
    # linked high and not PIE, the page zero's end (slide included) is the lowest address a task can use,
    # and __GUEST holds the low 4 GB for Linux programs
    ${cc} -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-pagezero_size,0x1000 \
      -Wl,-image_base,0x100000000000 -Wl,-no_pie -Wl,-segaddr,__GUEST,0x10000 \
      -o elftrans elftrans.o syscalls.o signals.o procfs.o procpeer.o events.o net.o futex.o fds.o tty.o process.o inotify.o sysv.o procnet.o netlink.o ns.o vdso.o follow.o compat32.o compat32_calls.o mach_excServer.o -lSystem

    as ${../../../src/Tools/elftrans/hello-linux.S} -o hello-linux.o
    ld -static -nostdlib -e _start -o hello-static hello-linux.o
    elfaot hello-static hello-linux

    # a static non-PIE musl program, loaded at the address it was linked for. Sources are named through their folder,
    # a file taken alone is called by its store path, which the compiler writes into the symbol table
    ${guestMuslCc} -O1 -static -fno-pie -no-pie \
      ${../../../src/Tools/elftrans}/hello-musl-threads.c -o musl-threads-static
    elfaot musl-threads-static hello-musl-threads
    for t in signals abort syscalls process proc net vdso; do
      ${guestMuslCc} -O1 -static -fno-pie -no-pie \
        ${../../../src/Tools/elftrans}/hello-$t.c -o $t-static
      elfaot $t-static hello-$t
    done

    ${lib.optionalString tests32 ''
    # the same tests as 32-bit programs, which run as they are
    as --32 ${../../../src/Tools/elftrans/hello-32.S} -o hello-32.o
    ld -m elf_i386 -static -nostdlib -e _start -o hello-32 hello-32.o
    mkdir -p tests-32
    for t in musl-threads signals abort syscalls process proc net; do
      ${musl32Cc} \
        ${../../../src/Tools/elftrans}/hello-$t.c -o tests-32/hello-$t
    done
    ${musl32Cc} \
      ${../../../src/Tools/elftrans}/hello-abi32.c -o tests-32/hello-abi32
    # with no arguments left it tests itself, with names it runs the first: 32 and 64-bit programs start each other
    ${guestMuslCc} -O1 -static -fno-pie -no-pie ${../../../src/Tools/elftrans}/hello-abi32.c -o abi-static
    elfaot abi-static tests-32/hello-abi64
    ''}

    as ${../../../src/Tools/elftrans/hello-jit.S} -o hello-jit.o
    ld -static -nostdlib -e _start -o jit-static hello-jit.o
    elfaot jit-static hello-jit

    as ${../../../src/Tools/elftrans/hello-absolute.S} -o hello-absolute.o
    ld -static -nostdlib -e _start -o absolute-static hello-absolute.o
    elfaot absolute-static hello-absolute

    cc -O0 -fno-pic -no-pie -nostdlib -static \
      -Wl,-e,_start -Wl,--emit-relocs \
      ${../../../src/Tools/elftrans}/hello-data-pointer.c \
      -o data-pointer-static
    elfaot data-pointer-static hello-data-pointer

    as ${../../../src/Tools/elftrans/libtiny.S} -o libtiny.o
    ld -shared -soname libtiny.so -o libtiny-raw.so libtiny.o
    elfaot libtiny-raw.so libtiny.so

    as ${../../../src/Tools/elftrans/libtiny-ro.S} -o libtiny-ro.o
    ld -shared -z notext -soname libtiny.so \
      -o libtiny-ro-raw.so libtiny-ro.o
    elfaot libtiny-ro-raw.so libtiny-ro.so

    as ${../../../src/Tools/elftrans/hello-dynamic.S} -o hello-dynamic.o
    ld -pie --no-dynamic-linker -e _start -o dynamic-raw \
      hello-dynamic.o -L. -l:libtiny-raw.so
    elfaot dynamic-raw hello-dynamic
    ''}
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 elftrans $out/usr/bin/elftrans
    install -Dm755 ${elfaotDarwin}/usr/bin/elfaot $out/usr/bin/elfaot
    install -Dm755 -t $out/usr/bin ${../../../src/Tools/elftrans}/elftrans-{bootstrap,shell}
    install -Dm755 hello-linux $out/usr/share/elftrans/hello-linux
    install -Dm755 hello-jit $out/usr/share/elftrans/hello-jit
    install -Dm755 hello-musl-threads $out/usr/share/elftrans/hello-musl-threads
    install -Dm755 hello-signals $out/usr/share/elftrans/hello-signals
    install -Dm755 hello-abort $out/usr/share/elftrans/hello-abort
    install -Dm755 hello-syscalls $out/usr/share/elftrans/hello-syscalls
    install -Dm755 hello-process $out/usr/share/elftrans/hello-process
    install -Dm755 hello-proc $out/usr/share/elftrans/hello-proc
    install -Dm755 hello-net $out/usr/share/elftrans/hello-net
    install -Dm755 hello-vdso $out/usr/share/elftrans/hello-vdso
    ${lib.optionalString (!isArm64) ''
    install -Dm755 hello-absolute $out/usr/share/elftrans/hello-absolute
    install -Dm755 hello-data-pointer $out/usr/share/elftrans/hello-data-pointer
    install -Dm755 hello-dynamic $out/usr/share/elftrans/hello-dynamic
    install -Dm755 libtiny.so $out/usr/share/elftrans/libtiny.so
    install -Dm755 libtiny-ro.so $out/usr/share/elftrans/libtiny-ro.so
    ${lib.optionalString tests32 ''
    install -Dm755 hello-32 $out/usr/share/elftrans/32/hello-32
    install -Dm755 -t $out/usr/share/elftrans/32 tests-32/*
    ''}
    ''}
    runHook postInstall
  '';

  dontFixup = true;
  # the musl test programs carry musl statically, elfaot comes from elfaot-darwin
  passthru.licenceSrcs = [ (if isArm64 then arm64Gnu.glibc.src else pkgsMusl.musl.src) ];
  passthru.licenceComponents = [ elfaotDarwin ];
  meta = with lib; {
    description = "Run a freestanding Linux ELF under PureDarwin";
    license = with licenses; [ mpl20 bsd2 mit ];
    platforms = platforms.unix;
  };
}
