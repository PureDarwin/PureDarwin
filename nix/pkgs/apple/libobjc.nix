# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, libSystem
, libcxxabiDylib
  # objc-os.mm's std::function throws bad_function_call, which libc++ owns
, libcxxDylib
  # 32-bit ARM has no hardware long-long-to-double, so the runtime needs the
  # compiler-rt builtins that 64-bit targets never reference.
, compilerRt ? null
, src
, appleSdk
}:

# Cross-builds Apple's objc4 runtime into /usr/lib/libobjc.A.dylib.
#
# Source: the vendored objc4 study repo at src/Libraries/objc4. The link recipe
# mirrors its objc.xcconfig (product objc.A, -lc++abi, the __objc_data sectalign,
# the order/unexported symbol lists, LIBC_NO_LIBCRASHREPORTERCLIENT).
#
# The C++/exception/unwind symbols objc references via -lc++abi come from our
# libcxxabiDylib (/usr/lib/libc++abi.dylib). Everything else resolves against
# libSystem. dyld here already implements the 3-arg _dyld_objc_notify_register
# ABI objc-os.mm uses, and recognizes __objc_* sections.

let

  cc = "${darwinCrossToolchain}/bin/${targetTriple}-clang";
  # All runtime/*.mm are part of libobjc (the -old variants self-gate on the
  # current config). objcdt/objcrt tools and their sources are not included.
  mmSrcs = [
    "hashtable2" "maptable" "NSObject" "objc-accessors" "objc-auto"
    "objc-block-trampolines" "objc-cache" "objc-cache-old" "objc-class"
    "objc-class-old" "objc-errors" "objc-exception" "objc-file" "objc-file-old"
    "objc-initialize" "objc-layout" "objc-loadmethod" "objc-load"
    "objc-lockdebug" "objc-opt" "objc-os" "objc-references" "objc-runtime"
    "objc-runtime-new" "objc-runtime-old" "objc-sel" "objc-sel-old"
    "objc-sel-set" "objc-sync" "objc-typeencoding" "objc-weak" "objc-zalloc"
    "Object" "Protocol"
  ];
  # Assembly linked into libobjc itself.
  asmSrcs = if targetTriple == "arm64-apple-darwin20.4" then [
    "Messengers.subproj/objc-msg-arm64"
    "objc-sel-table"
  ] else if targetTriple == "riscv64-apple-darwin20.4" then [
    # the block trampolines go in their own dylib, see trampSrcs
    "Messengers.subproj/objc-msg-riscv64"
    "objc-sel-table"
  ] else if lib.hasPrefix "armv6-" targetTriple then [
    # No block trampolines: they are built out of Thumb-2 and nothing in the
    # sources above references them.
    "Messengers.subproj/objc-msg-arm"
    "objc-sel-table"
  ] else [
    "Messengers.subproj/objc-msg-x86_64"
    "objc-sel-table"
  ];
  # objc-block-trampolines.mm dlopens these from /usr/lib/libobjc-trampolines.dylib
  # and remaps its __TEXT, so they need a dylib of their own like Apple's
  trampSrcs = if targetTriple == "arm64-apple-darwin20.4" then [
    "objc-blocktramps-arm64"
  ] else if targetTriple == "riscv64-apple-darwin20.4" then [
    "objc-blocktramps-riscv64"
  ] else lib.optionals (lib.hasPrefix "x86_64-" targetTriple) [
    "objc-blocktramps-x86_64"
  ];
in
stdenv.mkDerivation {
  pname = "puredarwin-libobjc";
  version = "1";

  inherit src;

  nativeBuildInputs = [ stdenv.cc ];

  buildPhase = ''
    runHook preBuild

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    O=src/Libraries/objc4
    # the private headers objc4 includes, from the open source projects in the tree
    PRIV=privhdr
    priv() { install -Dm644 "src/$2" "$PRIV/$1"; }
    L=Libraries/libSystem
    priv objc-shared-cache.h Libraries/dyld/upstream/include/objc-shared-cache.h
    priv mach-o/dyld_priv.h Libraries/dyld/upstream/include/mach-o/dyld_priv.h
    priv _simple.h $L/libplatform/private/_simple.h
    priv os/lock_private.h $L/libplatform/private/os/lock_private.h
    priv os/base_private.h $L/pthread/compat-include/os/base_private.h
    priv crt_externs.h $L/libc/include/crt_externs.h
    priv os/linker_set.h $L/libc/os/linker_set.h
    priv os/variant_private.h $L/libc/os/variant_private.h
    priv os/tsd.h $L/libsystem_kernel/os/tsd.h
    for h in qos_private spinlock_private tsd_private workqueue_private; do
      priv pthread/$h.h $L/pthread/private/pthread/$h.h
    done
    priv sys/qos_private.h $L/pthread/private/sys/qos_private.h
    # pthread's tsd_private.h reaches the commpage layout through System/machine/cpu_capabilities.h
    for a in machine i386 arm riscv; do
      priv System/$a/cpu_capabilities.h $L/libmalloc/compat-include/System/$a/cpu_capabilities.h
    done
    for a in i386 arm riscv; do
      priv $a/cpu_capabilities.h Kernel/xnu/osfmk/$a/cpu_capabilities.h
    done
    priv Block_private.h Kernel/xnu/libkern/libkern/Block_private.h
    priv kern/restartable.h Kernel/xnu/osfmk/kern/restartable.h
    priv mach/shared_region.h Kernel/xnu/osfmk/mach/shared_region.h
    priv os/reason_private.h Kernel/xnu/libkern/os/reason_private.h
    priv sys/reason.h Kernel/xnu/bsd/sys/reason.h
    # no crash reporter: PD's stub, the same no-op macros Libc's header gives under LIBC_NO_LIBCRASHREPORTERCLIENT
    install -Dm644 tools/dyld-cache-builder/include/CrashReporterClient.h $PRIV/CrashReporterClient.h

    # Build a self-consistent <objc/*.h> include dir from objc4's own headers,
    # so our sources see the headers matching the runtime we compile (not the
    # SDK's copy).
    mkdir -p incdir/objc
    cp -a $O/runtime/*.h incdir/objc/

    # objc-probes.h is normally generated by `dtrace -h` from objc-probes.d.
    # PD has no DTrace, so stub the two probe macros objc-exception.mm uses as
    # no-ops (runtime/ is read-only in the store, so put it on the -I path).
    mkdir -p genhdr
    cat > genhdr/objc-probes.h <<'EOF'
    #ifndef _OBJC_PROBES_H
    #define _OBJC_PROBES_H
    #define OBJC_RUNTIME_OBJC_EXCEPTION_THROW(arg0) do {} while (0)
    #define OBJC_RUNTIME_OBJC_EXCEPTION_RETHROW() do {} while (0)
    #define OBJC_RUNTIME_OBJC_EXCEPTION_THROW_ENABLED() (0)
    #define OBJC_RUNTIME_OBJC_EXCEPTION_RETHROW_ENABLED() (0)
    #endif
    EOF

    # -fno-objc-arc: objc4 runtime is MRC. RTTI/exceptions on (objc-exception,
    # private_typeinfo). Our incdir is ahead of -isysroot so <objc/*> is ours.
    # -fno-delete-null-pointer-checks is required, not cosmetic. objc4 reaches
    # nil through C++ member functions on objc_object - objc_release(nil) calls
    # objc_object::isTaggedPointerOrNil(), whose "!this" is exactly the null
    # check that matters. C++ says "this" is never null, so without this flag
    # clang folds that test away and objc_release(nil) dereferences 0.
    CXXFLAGS="-x objective-c++ -std=gnu++14 -fms-extensions -fno-pack-struct -fno-objc-arc -fexceptions \
      -fno-delete-null-pointer-checks \
      -fobjc-exceptions -fPIC -Os -DNDEBUG -DLIBC_NO_LIBCRASHREPORTERCLIENT \
      -D__PUREDARWIN__=1 \
      -Wno-undef-prefix \
      -isysroot $DARWIN_SDK_ROOT \
      -Igenhdr -Iincdir -I$O/runtime -I$PRIV -I${libSystem}/usr/include \
      -I${src}/src/Libraries/libunwind/include"

    objs=""
    source ${../../lib/pcc.sh}
    for s in ${lib.concatStringsSep " " mmSrcs}; do
      pcc ${cc} $CXXFLAGS -c "$O/runtime/$s.mm" -o "$(basename $s).o"
      objs="$objs $(basename $s).o"
    done
    for s in ${lib.concatStringsSep " " asmSrcs}; do
      pcc ${cc} -isysroot "$DARWIN_SDK_ROOT" -I$O/runtime -c "$O/runtime/$s.s" -o "$(basename $s).o"
      objs="$objs $(basename $s).o"
    done
    pcc_wait

    # Link. Flags mirror objc.xcconfig; -fixup_chains is PD's eager-bind fix.
    ${cc} -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -L${libSystem}/usr/lib -L${libcxxabiDylib}/usr/lib -L${libcxxDylib}/usr/lib \
      ${lib.optionalString (compilerRt != null) "${compilerRt}/lib/libcompiler_rt.a"} \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,/usr/lib/libobjc.A.dylib \
      -compatibility_version 1 -current_version 1 \
      -Wl,-init,__objc_init \
      -Wl,-sectalign,__DATA,__objc_data,0x1000 \
      -Wl,-order_file,$O/libobjc.order \
      -Wl,-unexported_symbols_list,$O/unexported_symbols \
      -Wl,-fixup_chains \
      -lc++abi -lc++ -lSystem \
      -o libobjc.A.dylib $objs

    tobjs=""
    for s in ${lib.concatStringsSep " " trampSrcs}; do
      pcc ${cc} -isysroot "$DARWIN_SDK_ROOT" -I$O/runtime -c "$O/runtime/$s.s" -o "$s.o"
      tobjs="$tobjs $s.o"
    done
    pcc_wait
    if [ -n "$tobjs" ]; then
      ${cc} -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
        -fuse-ld=${nativeLd}/bin/ld -nostdlib \
        -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
        -L${libSystem}/usr/lib \
        -Wl,-platform_version,macos,26.5,26.5 \
        -Wl,-install_name,/usr/lib/libobjc-trampolines.dylib \
        -compatibility_version 1 -current_version 1 \
        -Wl,-fixup_chains \
        -lSystem \
        -o libobjc-trampolines.dylib $tobjs
    fi

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib $out/usr/include/objc
    cp libobjc.A.dylib $out/usr/lib/
    [ -e libobjc-trampolines.dylib ] && cp libobjc-trampolines.dylib $out/usr/lib/
    ln -s libobjc.A.dylib $out/usr/lib/libobjc.dylib
    cp -a incdir/objc/. $out/usr/include/objc/
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Apple objc4 Objective-C runtime, cross-built as /usr/lib/libobjc.A.dylib";
    platforms = platforms.unix;
  };
}
