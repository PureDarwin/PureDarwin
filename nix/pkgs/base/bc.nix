# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, lzip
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

  nativeBuildInputs = [ lzip ];

  # the nixpkgs source is an lzip-compressed tarball
  unpackPhase = ''
    runHook preUnpack
    mkdir "bc-${bc.version}"
    lzip -dc "$src" | tar xf - -C "bc-${bc.version}" --strip-components=1 --mode=+w
    cd "bc-${bc.version}"
    runHook postUnpack
  '';

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"

    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    cflags="-isysroot $DARWIN_SDK_ROOT -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include"
    ldflags="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    # configure probes the build host, so name the Darwin host directly; the release
    # tarball ships the generated parser and libmath.h, so no bison or bootstrap run.
    ./configure --host=x86_64-apple-darwin --prefix=$out \
      CC="$cc" CFLAGS="-O2 $cflags" LDFLAGS="$ldflags" LIBS="-lSystem" \
      --without-readline --without-libedit

    # only the programs: doc/ needs makeinfo for texinfo output
    make SUBDIRS="lib bc dc" -j$NIX_BUILD_CORES

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    mkdir -p $out/bin $out/share/man/man1
    cp bc/bc dc/dc $out/bin/
    cp doc/bc.1 doc/dc.1 $out/share/man/man1/

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "GNU bc, cross-built for PureDarwin";
    platforms = platforms.unix;
  };
}
