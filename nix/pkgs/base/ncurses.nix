# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
, libSystem
, ncurses
, appleSdk
}:

let
in
stdenv.mkDerivation {
  pname = "puredarwin-ncurses";
  inherit (ncurses) version;
  src = ncurses.src;

  nativeBuildInputs = [
    ncurses
  ];

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"
    export CPPFLAGS="-I${libSystem}/usr/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -Wl,-undefined,dynamic_lookup -lSystem"

    # --with-fallbacks bakes a few descriptions into the library so curses
    # still works if /usr/share/terminfo is missing. The full database is
    # installed below. --disable-mixed-case gives the macOS hashed layout
    # (61/alacritty), which a case-insensitive root filesystem needs.
    ./configure \
      --host=${targetTriple} \
      --build=$(cc -dumpmachine) \
      --prefix=$out \
      --without-cxx \
      --without-cxx-binding \
      --without-ada \
      --without-manpages \
      --without-tests \
      --without-debug \
      --without-shared \
      --with-normal \
      --disable-db-install \
      --disable-stripping \
      --enable-widec \
      --disable-mixed-case \
      --with-fallbacks=xterm,xterm-256color,linux,vt100,vt220,ansi,tmux-256color,screen-256color \
      --with-terminfo-dirs=/usr/share/terminfo \
      --with-default-terminfo-dir=/usr/share/terminfo

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install

    # --enable-widec names everything with a "w" suffix, but configure scripts
    # probe for -lncurses/-lcurses. Without these they conclude curses is
    # missing, which is how nano's configure fails.
    for l in ncurses curses; do
      ln -sf libncursesw.a "$out/lib/lib$l.a"
    done
    ln -sf libpanelw.a "$out/lib/libpanel.a"
    ln -sf libmenuw.a "$out/lib/libmenu.a"
    ln -sf libformw.a "$out/lib/libform.a"

    # the tools go to /usr/bin, tset, reset and tabs stay out
    mkdir -p $out/usr/bin
    for p in tic infocmp tput toe clear; do
      mv "$out/bin/$p" $out/usr/bin/
    done
    rm -f $out/bin/tset $out/bin/reset $out/bin/tabs $out/bin/captoinfo $out/bin/infotocap

    # the database, compiled by the build host's tic of the same release.
    # That tic writes letter directories, renamed here to the two-hex-digit
    # ones the target library reads. kitty and ghostty set TERM to
    # xterm-kitty and xterm-ghostty, aliases of the upstream entries.
    db=$out/usr/share/terminfo
    mkdir -p $db
    cp misc/terminfo.src terminfo-pd.src
    printf '%s\n' "xterm-kitty|KovId's TTY," "	use=kitty," \
      "xterm-ghostty|Ghostty terminal emulator," "	use=ghostty," >> terminfo-pd.src
    tic -x -s -o $db terminfo-pd.src
    for d in $db/?; do
      h=$(printf '%02x' "'$(basename "$d")")
      mkdir -p $db/$h
      mv "$d"/* $db/$h/
      rmdir "$d"
    done
    for t in alacritty xterm-kitty ghostty xterm-ghostty tmux-256color screen-256color xterm-256color vt100 linux; do
      test -f $db/$(printf '%02x' "'$t")/$t || { echo "missing terminfo entry $t" >&2; exit 1; }
    done

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    platforms = platforms.unix;
  };
}
