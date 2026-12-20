# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# htop, the interactive process viewer, cross-built for PureDarwin under the GPL-2.0-only licence
{ stdenv
, lib
, autoconf
, automake
, gnumake
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, iokit
, htop
, ncurses
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-htop";
  inherit (htop) version src;

  nativeBuildInputs = [ autoconf automake gnumake ];

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"

    # the release tarball from GitHub has no configure script
    autoreconf -fi

    export CPPFLAGS="-I${libSystem}/usr/include -I${ncurses}/include/ncursesw -I${ncurses}/include -I${../../../src/Kernel/Extensions/Storage/IOStorageFamily/include} -F${iokit}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks -F$DARWIN_SDK_ROOT/System/Library/Frameworks"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${ncurses}/lib -L${corefoundation}/usr/lib -L${iokit}/usr/lib -F${iokit}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks -F$DARWIN_SDK_ROOT/System/Library/Frameworks -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    # configure probes curses by linking, so give it the cross-built static ncurses
    export CURSES_CFLAGS="-I${ncurses}/include/ncursesw -I${ncurses}/include"
    export CURSES_LIBS="-L${ncurses}/lib -lncursesw"

    ./configure \
      --host=${targetTriple} \
      --build=$(cc -dumpmachine) \
      --prefix=/usr \
      --sysconfdir=/etc \
      --enable-unicode \
      --disable-hwloc \
      --disable-affinity \
      --disable-backtrace \
      --disable-demangling \
      --disable-capabilities \
      --disable-delayacct \
      --disable-sensors \
      --disable-pcp \
      --disable-openvz \
      --disable-vserver \
      --disable-ancient-vserver

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install DESTDIR=$out
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "htop, cross-built for PureDarwin";
    license = lib.licenses.gpl2Only;
    platforms = lib.platforms.unix;
  };
}
