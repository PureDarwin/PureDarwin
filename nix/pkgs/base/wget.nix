# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# wget, the non-interactive network downloader, cross-built for PureDarwin under the GPL-3.0-or-later licence
{ stdenv
, lib
, lzip
, darwinCrossToolchain
, nativeLd
, libSystem
, wget
, openssl
, zlib
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-wget";
  inherit (wget) version;

  src = wget.src;

  nativeBuildInputs = [ lzip ];

  # the nixpkgs source is an lzip-compressed tarball; unpack it through lzip
  # instead of relying on the host tar having lzip support
  unpackPhase = ''
    runHook preUnpack
    mkdir "wget-${wget.version}"
    lzip -dc "$src" | tar xf - -C "wget-${wget.version}" --strip-components=1 --mode=+w
    cd "wget-${wget.version}"
    runHook postUnpack
  '';

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"
    export CPPFLAGS="-I${libSystem}/usr/include -I${openssl}/include -I${zlib}/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${openssl}/lib -L${zlib}/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    # pkg-config's modules are not available to the cross compiler, so name the
    # two libraries configure asks for; everything else stays disabled
    export OPENSSL_CFLAGS="-I${openssl}/include"
    export OPENSSL_LIBS="-L${openssl}/lib -lssl -lcrypto"
    export ZLIB_CFLAGS="-I${zlib}/include"
    export ZLIB_LIBS="-L${zlib}/lib -lz"

    # macOS spells these symbols with the $INODE64 suffix in its headers, so
    # configure's headerless link probe sees no unsuffixed export in libSystem.
    export ac_cv_func_lstat=yes
    export ac_cv_func_fstatat=yes
    export ac_cv_func_readdir=yes

    ./configure \
      --host=${targetTriple} \
      --build=$(cc -dumpmachine) \
      --prefix=/usr \
      --sysconfdir=/etc \
      --disable-nls \
      --disable-iri \
      --disable-pcre2 \
      --disable-pcre \
      --without-libpsl \
      --without-libuuid \
      --without-metalink \
      --without-cares \
      --with-ssl=openssl \
      --with-zlib

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install DESTDIR=$out
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "GNU Wget, cross-built for PureDarwin";
    license = licenses.gpl3Plus;
    platforms = platforms.unix;
  };
}
