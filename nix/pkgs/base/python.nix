# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, gnumake
, pkg-config
, darwinCrossToolchain
, nativeLd
, libSystem
, python3
, zlib
, openssl
, libffi
, bzip2
, xz
, sqlite
, ncurses
, libedit
, systemConfigurationInclude
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  libDeps = [ zlib openssl libffi bzip2 xz sqlite libedit ];
in
stdenv.mkDerivation {
  pname = "puredarwin-python";
  inherit (python3) version src;

  nativeBuildInputs = [ gnumake pkg-config python3 ];

  postPatch = ''
    substituteInPlace configure \
      --replace-fail '*-*-cygwin*)
		ac_sys_system=Cygwin
		;;' '*-*-cygwin*)
		ac_sys_system=Cygwin
		;;
	*-*-darwin*)
		ac_sys_system=Darwin
		;;' \
      --replace-fail '*-*-cygwin*)
		_host_ident=
		;;' '*-*-cygwin*)
		_host_ident=
		;;
	*-*-darwin*)
		_host_ident=$host_cpu
		;;'
  '';

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export CXX="${darwinCrossToolchain}/bin/${targetTriple}-clang++"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"
    export PKG_CONFIG_LIBDIR="${lib.concatMapStringsSep ":" (p: "${p}/lib/pkgconfig") libDeps}"
    export CPPFLAGS="-I${libSystem}/usr/include ${lib.concatMapStringsSep " " (p: "-I${p}/include") libDeps} -I${ncurses}/include/ncursesw -I${ncurses}/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export CXXFLAGS="$CFLAGS"
    # configure puts -framework CoreFoundation in LIBS (taken out of the Makefile below), the SDK stub lets its
    # link tests, the OpenSSL one among them, find it
    export LDFLAGS="-F$DARWIN_SDK_ROOT/System/Library/Frameworks -isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib ${lib.concatMapStringsSep " " (p: "-L${p}/lib") (libDeps ++ [ ncurses ])} -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -Wl,-undefined,dynamic_lookup -lSystem"

    export ac_cv_file__dev_ptmx=yes
    export ac_cv_file__dev_ptc=no
    export ac_cv_buggy_getaddrinfo=no
    export ac_cv_little_endian_double=yes
    export ac_cv_working_tzset=yes
    export ac_cv_func_clock_nanosleep=no
    export ac_cv_func_close_range=no
    export ac_cv_func_closefrom=no
    export ac_cv_func_copy_file_range=no
    export ac_cv_func_fdwalk=no
    export ac_cv_func_dup3=no
    export ac_cv_func_fexecve=no
    export ac_cv_func_fork1=no
    export ac_cv_func_futimesat=no
    export ac_cv_func_getresgid=no
    export ac_cv_func_getresuid=no
    export ac_cv_func_memrchr=no
    export ac_cv_func_mremap=no
    export ac_cv_func_mkfifoat=no
    export ac_cv_func_mknodat=no
    export ac_cv_func_pipe2=no
    export ac_cv_func_plock=no
    export ac_cv_func_posix_spawn_file_actions_addclosefrom_np=no
    export ac_cv_func_posix_fadvise=no
    export ac_cv_func_posix_fallocate=no
    export ac_cv_func_preadv2=no
    export ac_cv_func_process_vm_readv=no
    export ac_cv_func_pthread_condattr_setclock=no
    export ac_cv_func_pthread_getcpuclockid=no
    export ac_cv_func_pwritev2=no
    export ac_cv_func_rtpSpawn=no
    export ac_cv_func_sched_rr_get_interval=no
    export ac_cv_func_sched_setaffinity=no
    export ac_cv_func_sched_setparam=no
    export ac_cv_func_sched_setscheduler=no
    export ac_cv_func_sem_clockwait=no
    export ac_cv_func_sendfile=no
    export ac_cv_func_setns=no
    export ac_cv_func_setresgid=no
    export ac_cv_func_setresuid=no
    export ac_cv_func_sigtimedwait=no
    export ac_cv_func_sigwaitinfo=no
    export ac_cv_func_splice=no
    export ac_cv_func_unshare=no
    export ac_cv_func_explicit_bzero=no
    export ac_cv_func_explicit_memset=no
    export ac_cv_func_sem_timedwait=no

    # -undefined dynamic_lookup lets every link test pass, so name the
    # static libraries each module needs instead of letting configure guess.
    export CURSES_CFLAGS="-I${ncurses}/include/ncursesw"
    export CURSES_LIBS="-lncursesw"
    export PANEL_CFLAGS="$CURSES_CFLAGS"
    export PANEL_LIBS="-lpanelw -lncursesw"
    export LIBEDIT_CFLAGS="-I${libedit}/include"
    export LIBEDIT_LIBS="-ledit -lncursesw"
    export BZIP2_CFLAGS="-I${bzip2}/include"
    export BZIP2_LIBS="-lbz2"
    export LIBLZMA_CFLAGS="-I${xz}/include"
    export LIBLZMA_LIBS="-llzma"
    export LIBSQLITE3_CFLAGS="-I${sqlite}/include"
    export LIBSQLITE3_LIBS="-lsqlite3"
    # urllib.request imports _scproxy on Darwin, without it meson, pip and anything else that fetches breaks.
    # The SDK has SystemConfiguration's stub but not its headers, those come from the tree.
    export CPPFLAGS="$CPPFLAGS -F$DARWIN_SDK_ROOT/System/Library/Frameworks -I${systemConfigurationInclude}"

    ./configure \
      --host=${targetTriple} \
      --build=$(cc -dumpmachine) \
      --prefix=/usr \
      --with-build-python=${python3}/bin/python3 \
      --without-ensurepip \
      --disable-test-modules \
      --disable-framework \
      --disable-shared \
      --with-system-ffi \
      --with-openssl=${openssl} \
      --with-openssl-rpath=no \
      --with-readline=editline

    substituteInPlace Makefile \
      --replace-quiet ' -framework CoreFoundation' "" \
      --replace-quiet '-framework SystemConfiguration' "" \
      --replace-quiet 'LIBS=		 -latomic' 'LIBS=' \
      --replace-fail \
        'MODULE_PYEXPAT_LDFLAGS=-lm $(LIBEXPAT_A)' \
        'MODULE_PYEXPAT_LDFLAGS=$(LIBEXPAT_A)' \
      --replace-fail \
        'MODULE__DECIMAL_LDFLAGS=-lm $(LIBMPDEC_A)' \
        'MODULE__DECIMAL_LDFLAGS=$(LIBMPDEC_A)'
    # the frameworks went out of every link line above, _scproxy is the one module that needs them
    sed -i 's|^MODULE__SCPROXY_LDFLAGS=.*|MODULE__SCPROXY_LDFLAGS=-framework SystemConfiguration -framework CoreFoundation|' Makefile
    grep -q '^MODULE__SCPROXY_STATE=yes' Makefile

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install DESTDIR="$out"
    # pip preinstalled, as macOS's python3 has it: the wheel ensurepip bundles, unpacked for the system
    # interpreter, with the commands pip would have written
    site=$out/usr/lib/python${lib.versions.majorMinor python3.version}/site-packages
    ${python3}/bin/python3 -m zipfile -e Lib/ensurepip/_bundled/pip-*.whl $site
    echo ensurepip > "$(echo $site/pip-*.dist-info)/INSTALLER"
    for n in pip pip3 pip${lib.versions.majorMinor python3.version}; do
      printf '#!/usr/bin/python3\nimport sys\nfrom pip._internal.cli.main import main\nif __name__ == "__main__":\n    sys.exit(main())\n' > $out/usr/bin/$n
      chmod 755 $out/usr/bin/$n
    done
    test -e $out/usr/lib/python${lib.versions.majorMinor python3.version}/lib-dynload/_scproxy.cpython-*-darwin.so
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    license = python3.meta.license;
    description = "CPython, cross-built for PureDarwin";
    platforms = platforms.unix;
  };
}
