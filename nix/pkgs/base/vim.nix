# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# vim for the terminal, /usr/bin/vi and /usr/bin/vim as on macOS, under the Vim licence
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, vim
, ncurses
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-vim";
  inherit (vim) version src;

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    # the SDK and headers go in CC itself, osdef.sh preprocesses with $(CC) alone to see what the headers declare
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include"
    export CPPFLAGS="-I${ncurses}/include/ncursesw -I${ncurses}/include"
    export CFLAGS="-O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${ncurses}/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    # the answers configure cannot get by running test programs on the build host
    export vim_cv_toupper_broken=no vim_cv_terminfo=yes vim_cv_tgetent=zero vim_cv_tty_group=world \
      vim_cv_tty_mode=0620 vim_cv_getcwd_broken=no vim_cv_stat_ignores_slash=yes \
      vim_cv_memmove_handles_overlap=yes ac_cv_small_wchar_t=no ac_cv_func_timer_create=no
    ./configure --host=${targetTriple} --build=$(cc -dumpmachine) --prefix=/usr \
      --with-features=normal --enable-gui=no --without-x --disable-darwin --disable-nls \
      --disable-netbeans --disable-canberra --disable-libsodium --disable-gpm --disable-sysmouse \
      --disable-selinux --disable-smack --disable-xattr \
      --with-tlib=ncursesw --with-compiledby=PureDarwin
    # osdef.h declares what old systems' headers left out, the SDK declares it all (and poll differently)
    printf '#!/bin/sh\necho "/* the SDK declares these */" > auto/osdef.h\n' > src/osdef.sh
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install DESTDIR=$out STRIP=true
    ln -s vim $out/usr/bin/vi
    # PureDarwin ships xxd on its own, the manual pages in other languages and the tutor stay out
    rm -f $out/usr/bin/xxd $out/usr/bin/vimtutor
    rm -rf $out/usr/share/man/*/man1/xxd.1 $out/usr/share/man/man1/xxd.1 $out/usr/share/man/man1/vimtutor.1
    find $out/usr/share/man -mindepth 1 -maxdepth 1 ! -name man1 -exec rm -rf {} +
    rt=$(echo $out/usr/share/vim/vim*)
    rm -rf $rt/tutor $rt/spell $rt/lang $rt/print $rt/tools $rt/pack
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Vim, cross-built for PureDarwin";
    license = lib.licenses.vim;
    platforms = lib.platforms.unix;
  };
}
