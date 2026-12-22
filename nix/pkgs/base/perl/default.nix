# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Perl for /usr/bin/perl. Perl's Configure has to run its probe programs on the target, so its answers come
# from config.sh, which Configure wrote on a PureDarwin 26.5 guest (see the comments in it). A host miniperl
# drives the build and every XS extension is linked into the one static perl binary.
{ stdenv
, lib
, gnumake
, darwinCrossToolchain
, nativeLd
, libSystem
, perl
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-perl";
  inherit (perl) version src;

  # perl itself runs the few build steps the cross Makefile hands to "a fully operational perl"
  nativeBuildInputs = [ gnumake perl ];

  postPatch = ''
    # Makefile.SH's darwin rule for miniperl links and runs a target one even when a host miniperl is given,
    # a cross build takes the generic rule, which links the host one in
    perl -0pi -e 's/(\tcase ")(\$\{osname\}\$\{osvers\}" in\n\tamigaos\*\))/$1\''${hostperl:+cross-}$2/' Makefile.SH
    grep -q 'case "''${hostperl:+cross-}''${osname}''${osvers}" in' Makefile.SH
    # a static perl writes the utilities with ../perl, which can't run here. Cross, they take ../miniperl as a
    # perl with dynamic extensions does, Cwd falls back to its pure Perl code there
    substituteInPlace utils/Makefile.PL --replace-fail \
      "my \$perl = defined \$Config{usedl} ? '../miniperl' : '../perl';" \
      "my \$perl = (defined \$Config{usedl} || \$Config{usecrosscompile}) ? '../miniperl' : '../perl';"
  '';

  configurePhase = ''
    runHook preConfigure

    # the host miniperl, from a pristine copy of the source before config.sh lands in it
    cp -R . ../host
    (cd ../host && sh Configure -des -Dcc=cc -Dprefix=$TMPDIR/hostperl -Dusedevel -Uusedl \
       && make -j$NIX_BUILD_CORES miniperl generate_uudmap)
    hostdir=$(cd ../host && pwd)

    # config.sh keeps the guest's own cc, ar and ranlib names, so Config.pm says what PureDarwin has.
    # These stand in for them during the build and carry the cross flags
    sdk="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    mkdir -p ../xbin ../xlib
    # perl links -lpthread -ldl -lm -lc, on Darwin all of them are libSystem
    for l in pthread dl m c; do ln -s ${libSystem}/usr/lib/libSystem.tbd ../xlib/lib$l.tbd; done
    xlib=$(cd ../xlib && pwd)
    cat > ../xbin/cc <<WRAP
    #!${stdenv.shell}
    cflags="-isysroot $sdk -I${libSystem}/usr/include -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    for a in "\$@"; do case \$a in -c|-E|-S|-M|-MM) exec ${darwinCrossToolchain}/bin/${targetTriple}-clang \$cflags "\$@" ;; esac; done
    # no -undefined dynamic_lookup: a symbol libSystem lacks has to fail the link
    exec ${darwinCrossToolchain}/bin/${targetTriple}-clang \$cflags "\$@" -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z \
      -L$xlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem
    WRAP
    printf '#!${stdenv.shell}\nexec ${darwinCrossToolchain}/bin/${targetTriple}-ar "$@"\n' > ../xbin/ar
    printf '#!${stdenv.shell}\nexec ${darwinCrossToolchain}/bin/${targetTriple}-ranlib "$@"\n' > ../xbin/ranlib
    printf '#!${stdenv.shell}\nexec ${darwinCrossToolchain}/bin/${targetTriple}-nm "$@"\n' > ../xbin/nm
    # installperl strips the static extension archives it copies on darwin
    printf '#!${stdenv.shell}\nexec ${darwinCrossToolchain}/bin/${targetTriple}-strip "$@"\n' > ../xbin/strip
    chmod +x ../xbin/*
    export PATH="$(cd ../xbin && pwd):$PATH"

    cp ${./config.sh} config.sh
    chmod u+w config.sh
    set_cfg() {
      grep -q "^$1=" config.sh || { echo "config.sh has no $1" >&2; exit 1; }
      sed -i "s|^$1=.*|$1='$2'|" config.sh
    }
    set_cfg usecrosscompile define
    set_cfg hostperl "$hostdir/miniperl"
    set_cfg hostgenerate "$hostdir/generate_uudmap"
    set_cfg hostosname linux
    set_cfg targetarch ${targetTriple}
    # Configure tests these by linking a call to the plain name. PureDarwin's libSystem only exports the
    # names <sys/stat.h>, <dirent.h> and <sys/select.h> map them to (lstat$INODE64, select$1050 and so on),
    # so the probes missed functions perl does get
    for f in lstat fstatfs getfsstat readdir seekdir telldir select; do set_cfg d_$f define; done
    # nothing perl calls lives in libutil, macOS's own perl links libSystem alone
    set_cfg libs '-lpthread -ldl -lm -lc'
    set_cfg perllibs '-lpthread -ldl -lm -lc'

    # the Makefile names the guest's /usr/bin/ar and /bin/ln, the build host has neither there
    makeOverrides=(AR=ar "LNS=ln -s")
    sh Configure -S
    make depend "''${makeOverrides[@]}"

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    # Time::HiRes runs its probe programs, which can't run here. Linked without -undefined dynamic_lookup,
    # a probe that links is as good an answer
    export TIME_HIRES_DONT_RUN_PROBES=1
    make -j$NIX_BUILD_CORES "''${makeOverrides[@]}"
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    # Config.pm as the guest sees it: the cross build's own settings go back to config.sh's values. The cross
    # config.sh comes back afterwards, timestamp and all, or make would remake its Makefiles from the other one
    cp -p config.sh ../config.sh.cross
    for v in usecrosscompile hostperl hostgenerate hostosname targetarch; do
      sed -i "s|^$v=.*|$(grep "^$v=" ${./config.sh})|" config.sh
    done
    ./miniperl -Ilib configpm
    cp -p ../config.sh.cross config.sh
    # install.perl leaves out installman, the man pages would land in $out itself with man1dir=none. With no
    # INSTALL_DEPENDENCE it doesn't go back over "all" either, which the restored config.sh would set off
    make install.perl DESTDIR="$out" INSTALL_DEPENDENCE= "''${makeOverrides[@]}"
    if grep -rl -e /build/ -e usecrosscompile=.define $out/usr/lib/perl5/*/darwin-2level/Config*.p?; then
      echo "the installed Config still describes the cross build" >&2
      exit 1
    fi
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "Perl, cross-built for PureDarwin";
    homepage = "https://www.perl.org/";
    # Perl is under the Artistic License or the GPL, version 1 or later, at the user's choice
    license = [ licenses.artistic1 licenses.gpl1Plus ];
    platforms = platforms.unix;
  };
}
