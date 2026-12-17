# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# bsdtar from libarchive (BSD-2-Clause) as /usr/bin/tar, the tar macOS ships. MacPorts unpacks its .tbz2
# archives with bsdtar switches such as -q that toybox tar does not take
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, libarchive
, bzip2
, xz
, zlib
, cmake
, ninja
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-bsdtar";
  inherit (libarchive) version src;

  # archives made on a Mac mark files as compressed, on ext4 they are written plainly and the mark is dropped
  # instead of failing the whole extraction
  patches = [ ../../patches/libarchive-compressed-flag.patch ];

  nativeBuildInputs = [ cmake ninja ];

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cmake -B build -G Ninja \
      -DCMAKE_SYSTEM_NAME=Darwin \
      -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
      -DCMAKE_C_COMPILER=${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -DCMAKE_AR=${darwinCrossToolchain}/bin/${targetTriple}-ar \
      -DCMAKE_RANLIB=${darwinCrossToolchain}/bin/${targetTriple}-ranlib \
      -DCMAKE_C_FLAGS="-isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include" \
      -DCMAKE_EXE_LINKER_FLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="${bzip2};${xz};${zlib}" \
      -DBZIP2_INCLUDE_DIR=${bzip2}/include -DBZIP2_LIBRARIES=${bzip2}/lib/libbz2.a \
      -DLIBLZMA_INCLUDE_DIR=${xz}/include -DLIBLZMA_LIBRARY=${xz}/lib/liblzma.a \
      -DZLIB_INCLUDE_DIR=${zlib}/include -DZLIB_LIBRARY=${zlib}/lib/libz.a \
      -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF \
      -DENABLE_TAR=ON -DENABLE_TAR_SHARED=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF \
      -DENABLE_OPENSSL=OFF -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DENABLE_LIBB2=OFF \
      -DENABLE_LZ4=OFF -DENABLE_LZO=OFF -DENABLE_ZSTD=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF \
      -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF -DENABLE_ACL=OFF -DENABLE_XATTR=OFF \
      -DENABLE_ICONV=OFF -DENABLE_TEST=OFF \
      -DENABLE_BZip2=ON -DENABLE_LZMA=ON -DENABLE_ZLIB=ON
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build bsdtar
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 build/bin/bsdtar $out/usr/bin/bsdtar
    ln -s bsdtar $out/usr/bin/tar
    install -Dm644 tar/bsdtar.1 $out/usr/share/man/man1/bsdtar.1
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "bsdtar from libarchive, the tar of macOS, cross-built for PureDarwin";
    license = licenses.bsd2;
    platforms = platforms.unix;
  };
}
