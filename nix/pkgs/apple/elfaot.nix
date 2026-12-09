# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, capstone }:

stdenv.mkDerivation {
  pname = "puredarwin-elfaot";
  version = "0.1";
  dontUnpack = true;
  buildInputs = [ capstone ];

  buildPhase = ''
    runHook preBuild
    cc -O2 -Wall -Wextra -I${../../../src/Tools/elftrans} \
      ${../../../src/Tools/elftrans/elfaot.c} \
      -lcapstone -o elfaot
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 elfaot $out/bin/elfaot
    runHook postInstall
  '';

  meta = with lib; {
    description = "Prepare static Linux x86-64 ELF for relocated PureDarwin execution";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.linux;
  };
}
