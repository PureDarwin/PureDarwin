# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, bc
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-bc";
  inherit (bc) version src;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"

    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    cflags="-isysroot $DARWIN_SDK_ROOT -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include"
    ldflags="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    # The build generates lib.c and the help strings with gen/strgen, so HOSTCC
    # must be the build host compiler while CC targets PureDarwin. History and
    # NLS are disabled: neither readline nor locale catalogues are shipped.
    CC="$cc" CFLAGS="-O2 $cflags" LDFLAGS="$ldflags" HOSTCC=cc HOSTCFLAGS="-O2" \
      ./configure.sh --prefix=$out --disable-history --disable-nls

    make -j$NIX_BUILD_CORES

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    make install

    # safe-install.sh creates the dc symlink under umask 077; macOS keeps
    # symlink permissions, so make it readable like a normal link.
    chmod -h 0755 $out/bin/dc

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Gavin Howard's bc and dc, cross-built for PureDarwin";
    license = licenses.bsd2;
    platforms = platforms.unix;
  };
}
