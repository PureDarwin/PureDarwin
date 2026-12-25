# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, glslang
, vulkanHeaders
, vulkanLoader
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# the offscreen triangle check (src/Tools/pdvktri) built for the venus image, run per icd to compare
# venus against lavapipe and the host's linux render
stdenv.mkDerivation {
  pname = "puredarwin-venus-tests";
  version = "0.1";
  src = ../../../src/Tools/pdvktri;

  nativeBuildInputs = [ glslang ];

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    glslangValidator -V --vn tri_vert -o tri_vert.h tri.vert
    glslangValidator -V --vn tri_frag -o tri_frag.h tri.frag
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -I${vulkanHeaders}/include -I. \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${vulkanLoader}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      pdvktri.c -lvulkan -lSystem -o pdvktri
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 pdvktri $out/usr/local/bin/pdvktri
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Offscreen Vulkan triangle for comparing venus with lavapipe";
    platforms = platforms.unix;
  };
}
