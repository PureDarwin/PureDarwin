# amd-dcn401-registers.nix - dcn_4_1_0_sh_mask.h, the display register fields of AMD's RDNA 4 cards
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# Linux's own copy of this header has no licence notice, so it is left out of the drm-kmod tree
# (drm-kmod-remove.txt). AMD publishes the same data under the MIT licence in the register database of umr, its
# debugger, and this makes the header from that.
{ lib, stdenvNoCC, fetchurl, linkFarm, python3, drmKmod }:

let
  rev = "64d9dd1c7e9075512de9ed0f130ece3f7a7c8300";
  umrFile = path: hash: fetchurl {
    url = "https://gitlab.freedesktop.org/tomstdenis/umr/-/raw/${rev}/${path}";
    name = baseNameOf path;
    inherit hash;
  };
in
stdenvNoCC.mkDerivation {
  pname = "amd-dcn401-registers";
  version = builtins.substring 0 12 rev;

  src = linkFarm "umr-registers" {
    "LICENSE" = umrFile "LICENSE" "sha256-mLGDoDm9+fjFNNAU5LT91mc3Mme1aAhCXkgs0qw5DQo=";
    "dcn_4_1_0.reg" = umrFile "database/ip/dcn_4_1_0.reg" "sha256-jYCvEHlNr8zB81jVXiHakEoJ1XWH6cb1TRSEMS+Aw1M=";
    "dcn_3_2_0.reg" = umrFile "database/ip/dcn_3_2_0.reg" "sha256-pLYwMGQbxdH2xNHayNuMtTdNl0yheRuxuT3Mwi4MDSI=";
  };
  nativeBuildInputs = [ python3 ];

  # the script is checked on the display block before, whose header in Linux is under the MIT licence
  buildPhase = ''
    runHook preBuild
    published=${drmKmod}/drivers/gpu/drm/amd/include/asic_reg/dcn/dcn_3_2_0_sh_mask.h
    head -n 30 $published | grep -q "Permission is hereby granted, free of charge"
    python3 ${./umr-sh-mask.py} check dcn_3_2_0.reg $published
    python3 ${./umr-sh-mask.py} write dcn_4_1_0.reg LICENSE dcn_4_1_0_sh_mask.h
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm644 dcn_4_1_0_sh_mask.h LICENSE -t $out
    runHook postInstall
  '';

  meta = {
    description = "Register fields of AMD's DCN 4.0.1 display block, from umr's database";
    homepage = "https://gitlab.freedesktop.org/tomstdenis/umr";
    license = lib.licenses.mit;
  };
}
