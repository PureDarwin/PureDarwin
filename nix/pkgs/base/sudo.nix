# sudo.nix - upstream sudo (ISC licence) for the runtime tree, built without PAM
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, sudo
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  # the command, its sudoers plugin and what they link, without the log server, the JSON audit plugin and the docs
  subdirs = "lib/util lib/eventlog lib/fuzzstub lib/iolog lib/protobuf-c plugins/sudoers src include";
in
stdenv.mkDerivation {
  pname = "puredarwin-sudo";
  inherit (sudo) version src;

  configurePhase = ''
    runHook preConfigure

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"
    export CPPFLAGS="-I${libSystem}/usr/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -Wl,-undefined,dynamic_lookup -lSystem"

    # the sudoers file's group is not checked (gid -1): a file the loader's host user owns shows the guest's own group
    # the link check passes for any name with undefined symbols allowed: keep out what libSystem lacks
    for fn in pipe2 reallocarray mempcpy stpcpy strchrnul memrchr rawmemchr secure_getenv getrandom explicit_bzero \
              dup3 accept4 mkostemp mkostemps getdelim getline error error_at_line vasprintf asprintf closefrom \
              fexecve execveat setresuid setresgid getresuid getresgid sched_getaffinity prctl close_range explicit_memset memset_explicit str2sig sig2str sigabbrev_np sigdescr_np strsignal_l freezero recallocarray getutsid pw_dup getgrouplist_2 mkdtempat_np setgroupent; do
      export "ac_cv_func_''${fn}=no"
    done

    export ac_cv_header_utmps_h=no
    export CC_FOR_BUILD=cc
    ./configure \
      --host=${targetTriple} \
      --build=$(cc -dumpmachine) \
      --prefix=/usr \
      --sysconfdir=/etc \
      --with-rundir=/var/run/sudo \
      --with-vardir=/var/db/sudo \
      --with-sudoers-gid=4294967295 \
      --enable-static-sudoers \
      --disable-shared-libutil \
      --disable-nls \
      --without-pam \
      --without-sendmail \
      --without-lecture \
      --disable-root-mailer \
      --disable-zlib \
      --disable-log-server \
      --disable-log-client \
      --with-noexec=no \
      --disable-intercept

    # the store holds no setuid files: the tree that runs sudo sets the bit
    sed -i 's/-m 04755/-m 0755/' src/Makefile

    # visudo moves its edited copy into place, which configure cannot look for while cross compiling
    echo '#define _PATH_MV "/bin/mv"' >> config.h

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES SUBDIRS="${subdirs}" SAMPLES=
    runHook postBuild
  '';

  # the build user cannot give files to root, and setuid is applied where the tree is used
  installPhase = ''
    runHook preInstall
    make install DESTDIR=$out SUBDIRS="${subdirs}" SAMPLES= INSTALL_OWNER=
    # the runtime tree makes its own state directories and sudoers
    rm -rf $out/var $out/etc
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "sudo, ISC licence";
    license = licenses.isc;
    platforms = platforms.unix;
  };
}
