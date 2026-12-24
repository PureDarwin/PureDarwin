{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, iokit
, libcxxDylib
, libzDylib
, bison
, flex
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

# dtrace(1) and libdtrace from Apple's dtrace-413, CDDL with some APSL files, kept as their own component.
# Built without CoreSymbolication, as Apple's dtrace_host configuration is. libdwarf and ctfconvert are not built.
let
  # the pid provider's instruction decoding: x86's disassembler, or arm64's fixed width words
  isa = if lib.hasPrefix "arm64" targetTriple then "arm64" else "i386";
  # libSystem without the code beside its headers, so a libc edit leaves dtrace alone
  libSystemDir = ../../../src/Libraries/libSystem;
  implementationExts = [ "c" "cc" "cpp" "cxx" "m" "mm" "s" "S" "swift" ];
  libSystemHeaders = lib.fileset.toSource {
    root = libSystemDir;
    fileset = lib.fileset.fileFilter (f: !(builtins.any f.hasExt implementationExts)) libSystemDir;
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-dtrace";
  version = "413";

  src = ../../../src/Userspace/CLI/System/dtrace;

  nativeBuildInputs = [ bison flex ];

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild

    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    PDLS="${libSystemHeaders}"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CXX="${darwinCrossToolchain}/bin/${targetTriple}-clang++"

    mkdir -p gen obj compat/System/sys
    cp ${../../../src/Kernel/xnu/bsd/sys/kas_info.h} compat/System/sys/kas_info.h
    cp ${../../../src/Kernel/xnu/bsd/sys/proc_info.h} compat/System/sys/proc_info.h

    bison -d -y -t -o gen/dt_grammar.c lib/libdtrace/common/dt_grammar.y
    cp gen/dt_grammar.h gen/y.tab.h
    flex -l -o gen/dt_lex.c lib/libdtrace/common/dt_lex.l

    INCS="-I$PDLS/libsystem_kernel/private_include -I$PDLS/libc -I$PDLS/pthread/private -I$PDLS/libplatform/private \
      -Ilib/libdtrace/common -Ilib/libdtrace/apple -Ilib/libdtrace/${isa} -Ilib/libctf/common -Ilib/libelf -Ilib/libproc \
      -Icompat/opensolaris -Icompat/opensolaris/sys -Iinclude -Igen -Icompat \
      -I${libSystem}/usr/include -I${corefoundation}/include"
    CFLAGS="-include pd/pd_dtrace_prefix.h -isysroot $SDK -F$SDK/System/Library/Frameworks -O2 -std=gnu11 \
      -DNDEBUG -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DDTRACE_USE_CORESYMBOLICATION=1 -Ipd $INCS -w"

    for f in lib/libelf/*.c lib/libctf/common/*.c lib/libproc/*.c lib/libdtrace/common/*.c \
             $(ls lib/libdtrace/apple/*.c | grep -v dt_module_apple) lib/libdtrace/${isa}/*.c gen/dt_grammar.c gen/dt_lex.c \
             compat/opensolaris/darwin_shim.c pd/pd_symbolication.c cmd/dtrace/dtrace.c; do
      $CC $CFLAGS -c $f -o obj/$(basename $f .c).o
    done
    # kernel symbols come from the kernel itself, dtrace_kernel_symbol_mode, not a symbolicator
    $CC ''${CFLAGS/-DDTRACE_USE_CORESYMBOLICATION=1/-DDTRACE_USE_CORESYMBOLICATION=0} \
      -c lib/libdtrace/apple/dt_module_apple.c -o obj/dt_module_apple.o
    $CXX ''${CFLAGS/-std=gnu11/-std=gnu++14} -c lib/libdtrace/apple/dt_ld.cpp -o obj/dt_ld.o

    LDF="-isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -L${libcxxDylib}/usr/lib -L${libzDylib}/usr/lib \
      -F${iokit}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5"

    $CXX $LDF -dynamiclib -install_name /usr/lib/libdtrace.dylib -compatibility_version 1 -current_version 1 \
      -Wl,-exported_symbols_list,lib/libdtrace/exports \
      -o libdtrace.dylib $(ls obj/*.o | grep -v /dtrace.o) -lc++ -lz -lCoreFoundation -lSystem
    $CC $LDF -o dtrace obj/dtrace.o -L. -ldtrace -framework IOKit -lCoreFoundation -lSystem

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/sbin $out/usr/lib $out/usr/share/man/man1 $out/usr/share/licenses/dtrace
    cp dtrace $out/usr/sbin/dtrace
    cp libdtrace.dylib $out/usr/lib/libdtrace.dylib
    cp cmd/dtrace/dtrace.1 $out/usr/share/man/man1/
    cp APPLE_LICENSE FileOrigins $out/usr/share/licenses/dtrace/
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "Apple dtrace-413 userland: dtrace(1) and libdtrace, CDDL, without CoreSymbolication and CTF tools";
    license = [ licenses.cddl licenses.apsl20 ];
    platforms = platforms.unix;
  };
}
