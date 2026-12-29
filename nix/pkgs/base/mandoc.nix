# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# mandoc, the man(1) viewer and formatter, cross-built for PureDarwin under the ISC licence
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, mandoc
, zlib
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-mandoc";
  inherit (mandoc) version src;

  # configure.local names every probe: mandoc's configure compiles and runs
  # test programs, and the PureDarwin libc is the target, not the host.
  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export CFLAGS="-O2 -isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include -I${zlib}/include"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${zlib}/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    cat > configure.local <<EOF
CC=$CC
AR=$AR
CFLAGS="$CFLAGS"
LDFLAGS="$LDFLAGS"
LDADD="-L${zlib}/lib"
PREFIX="$out"
BINDIR="$out/usr/bin"
SBINDIR="$out/usr/sbin"
MANDIR="$out/usr/share/man"
BIN_FROM_SBIN="../bin"
MANPATH_DEFAULT="/usr/share/man:/share/man:/usr/local/share/man:/usr/local/man"
MANPATH_BASE="/usr/share/man:/share/man"
OSENUM=MANDOC_OS_OTHER
OSNAME="PureDarwin"
UTF8_LOCALE=en_US.UTF-8
BINM_PAGER=less
LN="ln -sf"
HAVE_ATTRIBUTE=1
HAVE_CMSG=1
HAVE_DIRENT_NAMLEN=1
HAVE_EFTYPE=1
HAVE_ENDIAN=0
HAVE_ERR=1
HAVE_FTS=1
HAVE_FTS_COMPARE_CONST=0
HAVE_GETLINE=1
HAVE_GETSUBOPT=1
HAVE_ISBLANK=1
HAVE_LESS_T=1
HAVE_MKDTEMP=1
HAVE_MKSTEMPS=1
HAVE_NANOSLEEP=1
HAVE_NTOHL=1
HAVE_O_DIRECTORY=1
HAVE_OHASH=0
HAVE_PATH_MAX=1
HAVE_PLEDGE=0
HAVE_PROGNAME=1
HAVE_REALLOCARRAY=0
HAVE_RECALLOCARRAY=0
HAVE_RECVMSG=1
HAVE_REWB_BSD=0
HAVE_REWB_SYSV=0
HAVE_SANDBOX_INIT=0
HAVE_STRCASESTR=1
HAVE_STRINGLIST=0
HAVE_STRLCAT=1
HAVE_STRLCPY=1
HAVE_STRNDUP=1
HAVE_STRPTIME=1
HAVE_STRSEP=1
HAVE_STRTONUM=0
HAVE_SYS_ENDIAN=0
HAVE_VASPRINTF=1
HAVE_WCHAR=1
EOF

    ./configure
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
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "mandoc, the man(1) viewer and formatter, cross-built for PureDarwin";
    license = licenses.isc;
    platforms = platforms.unix;
  };
}
