# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, src ? ../../../src/Tests/avx512
, targetTriple ? "x86_64-apple-darwin20.4" }:

# avx512test, vector registers across context switches, signals, fork, exec and thread states
stdenv.mkDerivation {
  pname = "puredarwin-avx512-test";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    # only hold.S may use AVX-512, the C code would promote threads that have to stay with AVX
    $cc -mavx512f -mavx512bw -c hold.S -o hold.o
    $cc -isysroot "$SDK" -mmacosx-version-min=26.5 -Wall -Wextra -O1 -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-platform_version,macos,26.5,26.5 \
      avx512test.c hold.o -lSystem -o avx512test
    runHook postBuild
  '';

  installPhase = ''
    install -Dm755 avx512test $out/usr/local/bin/avx512test
  '';

  meta.platforms = lib.platforms.unix;
}
