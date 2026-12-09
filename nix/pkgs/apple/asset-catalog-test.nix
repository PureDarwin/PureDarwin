# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# asset-catalog-test.nix - builds AppKit's asset catalog reader for the build host and checks it
# against what macOS returns for the same catalog, the build fails when a check does
{ stdenv, lzfse, zlib
, src }:

stdenv.mkDerivation {
  pname = "puredarwin-asset-catalog-test";
  version = "0.1";
  inherit src;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    cp ${../../../src/Frameworks/AppKit/PDAssetCatalog.h} PDAssetCatalog.h
    cp ${../../../src/Frameworks/AppKit/PDAssetCatalog.m} PDAssetCatalog.c
    $CC -O1 -Wall -I. -I${lzfse}/include -I${zlib.dev}/include PDAssetCatalog.c catalog_test.c \
      -L${lzfse}/lib -L${zlib}/lib -llzfse -lz -lm -o catalog_test
    ./catalog_test test.car expected.txt | tee results.txt
    runHook postBuild
  '';

  installPhase = ''
    install -Dm644 results.txt $out/results.txt
  '';
}
