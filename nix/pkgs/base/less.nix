# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# less, taken under its Less License (BSD-2-Clause style) side of the GPLv3 dual licence
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, less
, ncurses
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-less";
  inherit (less) version src;

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export CPPFLAGS="-I${libSystem}/usr/include -I${ncurses}/include/ncursesw -I${ncurses}/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${ncurses}/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    # every link test passes against libSystem alone, so the terminal library is named here
    export ac_cv_lib_tinfo_tgetent=no ac_cv_lib_tinfow_tgetent=no ac_cv_lib_xcurses_initscr=no
    export ac_cv_lib_ncursesw_initscr=yes ac_cv_lib_ncurses_initscr=no ac_cv_lib_curses_initscr=no
    export ac_cv_lib_termcap_tgetent=no ac_cv_lib_termlib_tgetent=no
    ./configure --host=${targetTriple} --build=$(cc -dumpmachine) --prefix=/usr \
      --with-regex=posix --with-editor=vi
    sed -i -E 's|^LIBS *=.*|LIBS = ${ncurses}/lib/libncursesw.a -lSystem|' Makefile
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 less $out/usr/bin/less
    install -Dm755 lesskey $out/usr/bin/lesskey
    install -Dm755 lessecho $out/usr/bin/lessecho
    install -Dm644 less.nro $out/usr/share/man/man1/less.1
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "less, the pager, for PureDarwin";
    license = { fullName = "Less License"; url = "https://www.greenwoodsoftware.com/less/license.html"; free = true; };
    platforms = lib.platforms.unix;
  };
}
