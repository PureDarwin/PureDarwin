# kit.nix - everything a PureDarwin machine needs to build nixpkgs, in one store path that "nix copy" takes there
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# On the machine: nix-build /nix/store/...-pd-stdenv-kit -A hello
{ runCommand
, nixpkgs
, sdkSrc
, bootstrapTools
, unpack
}:

runCommand "pd-stdenv-kit" { } ''
  mkdir -p $out
  cp ${./native.nix} $out/native.nix
  cp ${./overlay.nix} $out/overlay.nix
  cp ${./platform.nix} $out/platform.nix
  cp ${./python-installer-destdir.patch} $out/python-installer-destdir.patch
  # storePath, a plain path would be copied into the store a second time
  cat > $out/default.nix <<EOF
  { overlays ? [ ] }:
  import ./native.nix {
    inherit overlays;
    nixpkgs = builtins.storePath "${nixpkgs}";
    sdkSrc = builtins.storePath "${sdkSrc}";
    bootstrapTools = builtins.storePath "${bootstrapTools}";
    unpack = builtins.storePath "${unpack}";
  }
  EOF
''
