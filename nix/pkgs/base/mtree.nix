# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# mtree(8) from Apple's file_cmds, BSD. MacPorts makes the folders of every port it builds with it
{ stdenv
, lib
, fetchzip
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  # the calls libSystem does not export
  pdSrc = ../../../src/Userspace/CLI/Base/mtree;
  digestHeader = ../../../src/Libraries/CommonCrypto/include/Private/CommonCrypto/CommonDigestSPI.h;
in
stdenv.mkDerivation rec {
  pname = "puredarwin-mtree";
  version = "479";
  src = fetchzip {
    url = "https://github.com/apple-oss-distributions/file_cmds/archive/refs/tags/file_cmds-${version}.tar.gz";
    sha256 = "1kvl7rph4v28xd92nl5a0j5bsvy2fmxn304cs0m2cc53p1svp270";
  };

  buildPhase = ''
    runHook preBuild
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    mkdir -p pd/CommonCrypto
    cp -r --no-preserve=mode ${pdSrc}/. pd/
    cp ${digestHeader} pd/CommonCrypto/CommonDigestSPI.h
    # libSystem has no RIPEMD-160, so that keyword is an unknown one
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $SDK -mmacosx-version-min=26.5 -O2 \
      -Wno-deprecated-declarations -Wno-deprecated-non-prototype -DENABLE_MD5 -DENABLE_SHA1 -DENABLE_SHA256 -Dgetwd=pd_getwd \
      -Imtree -Icksum -Ipd -I${libSystem}/usr/include -I${corefoundation}/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      mtree/*.c cksum/crc.c pd/pd_mtree.c -lCoreFoundation -lSystem -o mtree.bin
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 mtree.bin $out/usr/sbin/mtree
    install -Dm644 mtree/mtree.8 $out/usr/share/man/man8/mtree.8
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Apple's mtree for PureDarwin";
    homepage = "https://github.com/apple-oss-distributions/file_cmds";
    license = [ lib.licenses.bsd3 lib.licenses.apple-psl20 ];
    platforms = lib.platforms.unix;
  };
}
