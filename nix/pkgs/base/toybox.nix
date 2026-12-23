# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, toybox
, gnumake
, zlib
# images that ship bsdtar as /usr/bin/tar leave toybox's tar wrapper out
, withTarWrapper ? true
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
in
stdenv.mkDerivation {
  pname = "puredarwin-toybox";
  inherit (toybox) version;
  src = toybox.src;

  nativeBuildInputs = [ gnumake ];

  # ls -l with POSIX dates, automake's mdate-sh and others read them
  patches = [ ../../patches/toybox-ls-posix-date.patch ];

  postPatch = ''
    # BSD/macOS ln -h is a synonym for -n; cp -c asks for clonefile with fallback to regular copy
    sed -i 's/NEWTOY(ln, "<1rt:Tvnfs"/NEWTOY(ln, "<1rt:Tvnhfs"/' toys/posix/ln.c
    sed -i 's/FLAG(n)||FLAG(T)/FLAG(n)||FLAG(h)||FLAG(T)/' toys/posix/ln.c
    sed -i 's/NEWTOY(cp, "<1(preserve):;/NEWTOY(cp, "<1(preserve):;c/' toys/posix/cp.c
    # cp -p keeps extended attributes on macOS
    sed -i 's/TT.pflags = _CP_mode|_CP_ownership|_CP_timestamps;/TT.pflags = _CP_mode|_CP_ownership|_CP_timestamps|_CP_xattr;/' toys/posix/cp.c
    grep -q '_CP_timestamps|_CP_xattr;' toys/posix/cp.c
  '';

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export HOSTCC=cc
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -L${zlib}/lib -Wl,-force_load,${zlib}/lib/libz.a -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -Wl,-undefined,dynamic_lookup -lSystem"
    export LDOPTIMIZE="-Wl,-dead_strip"

    chmod +x scripts/*.sh
    patchShebangs scripts/

    make allnoconfig
    for opt in \
      AWK BASENAME CAT CHMOD CLEAR CMP CP CUT DATE DD DF DIFF DIRNAME DU \
      ECHO ENV EXPR FALSE FIND GREP GUNZIP GZIP HEAD HOSTNAME ID KILL LN \
      LS MKDIR MKNOD MORE MV NETCAT PATCH PRINTF PWD READLINK REALPATH \
      RESET RM RMDIR SED SEQ SH SLEEP SORT STAT \
      TAIL TAR TEST TOUCH TR TRUE \
      TIMEOUT TRUNCATE TTY UNAME UNIQ VI WC WHICH WHOAMI XARGS YES \
      MD5SUM CKSUM SHA1SUM SHA256SUM SHA512SUM \
      CAL CHGRP CPIO EGREP FGREP GETCONF GROUPS INSTALL LOGGER SHUF \
      TAC TIME UUIDGEN W WHO XXD ZCAT BZCAT \
      OD STRINGS UNLINK; do
      if LC_ALL=C grep -q "^CONFIG_''${opt}=" .config 2>/dev/null; then
        sed -i "s/^CONFIG_''${opt}=.*/CONFIG_''${opt}=y/" .config
      elif LC_ALL=C grep -q "^# CONFIG_''${opt} is not set" .config 2>/dev/null; then
        sed -i "s/^# CONFIG_''${opt} is not set/CONFIG_''${opt}=y/" .config
      else
        echo "CONFIG_''${opt}=y" >> .config
      fi
    done

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES toybox
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/bin
    cp toybox $out/bin/toybox
    LC_ALL=C grep -oE '^CONFIG_[A-Z0-9_]+=y$' .config \
      | sed -e 's/^CONFIG_//' -e 's/=y$//' \
      | tr 'A-Z' 'a-z' > $out/applets.txt
    # toybox answers to nc as netcat, scripts call it by that name
    grep -qx netcat $out/applets.txt && echo nc >> $out/applets.txt
    mkdir -p $out/usr/bin
    ${lib.optionalString withTarWrapper ''
    # Mac programs spawn tar by its /usr/bin path and pass bsdtar's metadata switch, which toybox tar does not know
    cat > $out/usr/bin/tar <<'WRAP'
#!/bin/sh
n=$#
while [ $n -gt 0 ]; do
  a=$1; shift; n=$((n - 1))
  case $a in
    --disable-copyfile|--no-mac-metadata) ;;
    *) set -- "$@" "$a" ;;
  esac
done
exec /bin/toybox tar "$@"
WRAP
    chmod 755 $out/usr/bin/tar
    ''}
    # Mac scripts check downloads with shasum -a N (Claude Code's install.sh for one), toybox only has shaNsum
    cat > $out/usr/bin/shasum <<'WRAP'
#!/bin/sh
a=1
while [ $# -gt 0 ]; do
  case $1 in
    -a) a=$2; shift 2 ;;
    -a*) a=''${1#-a}; shift ;;
    --algorithm=*) a=''${1#*=}; shift ;;
    --) shift; break ;;
    *) break ;;
  esac
done
case $a in
  1|256|512) exec /bin/toybox sha''${a}sum "$@" ;;
  *) echo "shasum: algorithm $a is not supported" >&2; exit 1 ;;
esac
WRAP
    chmod 755 $out/usr/bin/shasum
    runHook postInstall
  '';

  # the wrapper runs on the build host against a stand-in toybox that prints what it was asked
  doInstallCheck = true;
  installCheckPhase = ''
    printf '#!/bin/sh\necho "$@"\n' > fake-toybox
    chmod +x fake-toybox
    sed "s#/bin/toybox#$PWD/fake-toybox#" $out/usr/bin/shasum > shasum-test
    check() { r=$(sh shasum-test "$@" 2>/dev/null) || r="exit $?"; echo "shasum $*: $r"; }
    [ "$(check -a 256 f)" = "shasum -a 256 f: sha256sum f" ]
    [ "$(check -a512 -c f)" = "shasum -a512 -c f: sha512sum -c f" ]
    [ "$(check --algorithm=1 f)" = "shasum --algorithm=1 f: sha1sum f" ]
    [ "$(check f g)" = "shasum f g: sha1sum f g" ]
    [ "$(check -a 384 f)" = "shasum -a 384 f: exit 1" ]
    grep -qx sha256sum $out/applets.txt
    grep -qx sha512sum $out/applets.txt
    grep -qx sha1sum $out/applets.txt
    # od, strings and unlink live in /usr/bin on macOS, scripts call them by name
    grep -qx od $out/applets.txt
    grep -qx strings $out/applets.txt
    grep -qx unlink $out/applets.txt
    printf ab > od-test
    [ "$($out/bin/toybox od -An -tc od-test | tr -s ' ')" = " a b" ]
    printf 'x\0hello\0y' > strings-test
    [ "$($out/bin/toybox strings strings-test)" = "hello" ]
    touch unlink-test
    $out/bin/toybox unlink unlink-test
    [ ! -e unlink-test ]
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    platforms = platforms.unix;
  };
}
