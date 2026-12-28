# default.nix - the x86_64-darwin bootstrap tools, cross built on Linux against PureDarwin's SDK
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# nixpkgs is a source path, the last release with x86_64-darwin. native.nix uses the result on PureDarwin itself.
{ lib
, callPackage
, nixpkgs
, localSystem
, appleSdkXcode
, darwinCrossToolchain
, nativeLd
}:

let
  sdkSrc = callPackage ./sdk.nix { inherit appleSdkXcode; };
  crossTools = callPackage ./cross-tools.nix {
    inherit darwinCrossToolchain nativeLd;
    targetPrefix = "x86_64-apple-darwin-";
  };
  pkgs = import nixpkgs {
    inherit localSystem;
    crossSystem = import ./platform.nix // { config = "x86_64-apple-darwin"; };
    config.allowUnsupportedSystem = true;
    overlays = [ (import ./overlay.nix { inherit sdkSrc crossTools; }) ];
  };
  tools = pkgs.callPackage "${nixpkgs}/pkgs/stdenv/darwin/stdenv-bootstrap-tools.nix" { };
in
{
  inherit sdkSrc pkgs tools;
  # what native.nix takes, the closure to copy to the guest
  kit = callPackage ./kit.nix {
    inherit nixpkgs sdkSrc;
    inherit (tools.bootstrapFiles) bootstrapTools unpack;
  };
}
