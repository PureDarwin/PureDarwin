# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# stty(1) from Apple's adv_cmds, the 4.4BSD stty macOS ships, BSD-3-Clause
{ stdenv
, lib
, fetchzip
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  # libSystem does not export strtonum yet, stty takes libc's own copy
  strtonum = ../../../src/Libraries/libSystem/libc/stdlib/FreeBSD/strtonum.c;
in
stdenv.mkDerivation rec {
  pname = "puredarwin-stty";
  version = "237";
  src = fetchzip {
    url = "https://github.com/apple-oss-distributions/adv_cmds/archive/refs/tags/adv_cmds-${version}.tar.gz";
    sha256 = "0pwlnq16s38syvzl6za5ak3xkjh9f98nyijax8l2a1f22mr88aj1";
  };

  buildPhase = ''
    runHook preBuild
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    # get_compat.h is libc's private header, stty only wants COMPAT_MODE from it, Unix 2003 mode as on macOS
    mkdir -p compat && echo "#define COMPAT_MODE(func, mode) (1)" > compat/get_compat.h
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $SDK -O2 -Icompat -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      stty/*.c ${strtonum} -lSystem -o stty.bin
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 stty.bin $out/bin/stty
    install -Dm644 stty/stty.1 $out/usr/share/man/man1/stty.1
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "stty from Apple's adv_cmds";
    homepage = "https://github.com/apple-oss-distributions/adv_cmds";
    license = lib.licenses.bsd3;
    platforms = lib.platforms.unix;
  };
}
