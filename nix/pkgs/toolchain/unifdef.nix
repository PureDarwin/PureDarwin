# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
}:

stdenv.mkDerivation {
  pname = "puredarwin-unifdef-native";
  version = "0.1";

  src = lib.fileset.toSource {
    root = ../../../tools/unifdef;
    fileset = ../../../tools/unifdef/unifdef.c;
  };

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    $CC -std=gnu89 -O2 unifdef.c -o unifdef
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/bin
    cp unifdef $out/bin/
    runHook postInstall
  '';

  meta = with lib; {
    description = "Native build of PureDarwin's tools/unifdef, for use as a build-time host tool";
    platforms = platforms.unix;
  };
}
