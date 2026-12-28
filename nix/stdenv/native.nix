# native.nix - nixpkgs for x86_64-darwin, built on PureDarwin itself from the cross built bootstrap tools
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ nixpkgs
, sdkSrc
, bootstrapTools
, unpack
, overlays ? [ ]
}:

import nixpkgs {
  localSystem = import ./platform.nix // { system = "x86_64-darwin"; };
  config.allowUnsupportedSystem = true;
  overlays = [ (import ./overlay.nix { inherit sdkSrc; }) ] ++ overlays;
  stdenvStages = args: import "${nixpkgs}/pkgs/stdenv/darwin" (args // {
    bootstrapFiles = { inherit bootstrapTools unpack; };
  });
}
