# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, iokit
, ncurses
, libutilDylib
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

# Apple's top with libtop (APSL 2.0), src/Userspace/top. ncurses and panel are linked statically
# as less does, humanize_number comes from /usr/lib/libutil.dylib
stdenv.mkDerivation {
  pname = "puredarwin-top";
  version = "144";

  src = ../../../src/Userspace/CLI/System/top;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $DARWIN_SDK_ROOT -F${iokit}/System/Library/Frameworks -F$DARWIN_SDK_ROOT/System/Library/Frameworks -Ipd -I${../../../src/Kernel/Extensions/Storage/IOStorageFamily/include} -I${libSystem}/usr/include -I${corefoundation}/include -I${ncurses}/include/ncursesw -I${ncurses}/include -DTOP_ANONYMOUS_MEMORY -fcommon -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Os -Wno-deprecated-declarations"
    LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -L${libutilDylib}/usr/lib -F${iokit}/System/Library/Frameworks -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5"
    failed=""
    for f in *.c; do
      $CC $CFLAGS -c $f -o ''${f%.c}.o || failed="$failed $f"
    done
    if [ -n "$failed" ]; then echo "failed:$failed"; exit 1; fi
    # libsystem_kernel exports these Mach and memorystatus calls but libSystem's link tbd (link-stubs) does not
    # list them yet, so they are left for dyld to find at run time
    for s in host_processor_sets host_processor_set_priv processor_set_tasks_with_flavor mach_port_space_basic_info memorystatus_control; do
      LDFLAGS="$LDFLAGS -Wl,-U,_$s"
    done
    $CC $LDFLAGS -o top *.o ${ncurses}/lib/libpanelw.a ${ncurses}/lib/libncursesw.a -framework IOKit -lCoreFoundation -lutil -lSystem
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm555 top $out/usr/bin/top
    install -Dm444 top.1 $out/usr/share/man/man1/top.1
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = {
    description = "Apple's top for PureDarwin";
    license = lib.licenses.apsl20;
    platforms = lib.platforms.unix;
  };
}
