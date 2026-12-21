# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, capstone
, musl
, gnumake
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, libSystem
, appleSdk
}:

let
  isArm64 = lib.hasPrefix "arm64-" targetTriple;
  cc = "${darwinCrossToolchain}/bin/${targetTriple}-clang";
  ar = "${darwinCrossToolchain}/bin/${targetTriple}-ar";
  ranlib = "${darwinCrossToolchain}/bin/${targetTriple}-ranlib";
  sdk = "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";
in
stdenv.mkDerivation {
  pname = "puredarwin-elfaot-darwin";
  version = "0.1";
  dontUnpack = true;
  nativeBuildInputs = [ gnumake ];

  buildPhase = ''
    runHook preBuild
    # the ELF definitions from musl (MIT), macOS has no elf.h
    ln -s ${musl.dev}/include/elf.h elf.h
    ${lib.optionalString (!isArm64) ''
    CFLAGS="-O2 -isysroot ${sdk} -mmacosx-version-min=26.5" \
      make -C ${capstone.src} CAPSTONE_ARCHS=x86 \
        CAPSTONE_STATIC=yes CAPSTONE_SHARED=no CAPSTONE_BUILD_CORE_ONLY=yes \
        CC=${cc} AR=${ar} RANLIB=${ranlib} BUILDDIR=$PWD/capstone
    ''}

    ${cc} -isysroot ${sdk} -mmacosx-version-min=26.5 \
      ${lib.optionalString isArm64 "-DELFAOT_NO_X86"} \
      -I${libSystem}/usr/include -I. ${lib.optionalString (!isArm64) "-I${capstone.src}/include"} \
      -I${../../../src/Tools/elftrans} -O2 -Wall -Wextra \
      -c ${../../../src/Tools/elftrans/elfaot.c} -o elfaot.o

    ${cc} -isysroot ${sdk} -mmacosx-version-min=26.5 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${lib.optionalString (!isArm64) "-Wl,-pagezero_size,0x1000"} \
      -o elfaot elfaot.o ${lib.optionalString (!isArm64) "capstone/libcapstone.a"} -lSystem
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 elfaot $out/usr/bin/elfaot
    runHook postInstall
  '';

  dontFixup = true;
  # capstone is linked in statically on x86_64, elf.h is musl's
  passthru.licenceSrcs = (lib.optional (!isArm64) capstone.src) ++ [ musl.src ];
  meta = with lib; {
    description = "Prepare Linux ELF for relocated PureDarwin execution";
    license = with licenses; [ mpl20 bsd2 bsd3 mit ];
    platforms = platforms.unix;
  };
}
