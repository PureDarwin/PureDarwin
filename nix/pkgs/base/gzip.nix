# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# gzip(1) from Apple's file_cmds, BSD. MacPorts packs man pages with gzip -9vnf and toybox has no -v
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, mtree
, bzip2
, xz
, zlib
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  compatHeader = ../../../src/Libraries/libSystem/libc/gen/get_compat.h;
in
stdenv.mkDerivation {
  pname = "puredarwin-gzip";
  # the same file_cmds archive
  inherit (mtree) version src;

  buildPhase = ''
    runHook preBuild
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    mkdir pd
    cp ${compatHeader} pd/get_compat.h
    # .Z files need funopen, which libSystem does not export
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $SDK -mmacosx-version-min=26.5 -O2 \
      "-DGZIP_APPLE_VERSION=\"$version\"" -DNO_COMPRESS_SUPPORT '-DZ_SUFFIX=".Z"' -Ipd -I${zlib}/include -I${bzip2}/include -I${xz}/include -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      gzip/gzip.c ${zlib}/lib/libz.a ${bzip2}/lib/libbz2.a ${xz}/lib/liblzma.a -lSystem -o gzip.bin
    runHook postBuild
  '';

  # toybox keeps its own in /bin, and zcat, as Apple's looks for file.gz.Z when it is given file.gz
  installPhase = ''
    runHook preInstall
    install -Dm755 gzip.bin $out/usr/bin/gzip
    install -Dm644 gzip/gzip.1 $out/usr/share/man/man1/gzip.1
    for t in gunzip gzcat; do
      ln -s gzip $out/usr/bin/$t
      ln -s gzip.1 $out/usr/share/man/man1/$t.1
    done
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Apple's gzip for PureDarwin";
    homepage = "https://github.com/apple-oss-distributions/file_cmds";
    license = [ lib.licenses.bsd2 lib.licenses.bsd3 ];
    platforms = lib.platforms.unix;
  };
}
