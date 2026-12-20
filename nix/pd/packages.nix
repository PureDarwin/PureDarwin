# packages.nix - the PureDarwin packages, once for every target; callPackage fills PureDarwin dependencies from the
# target's set, the arguments given here are the nixpkgs inputs a recipe builds from
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage }:

let
  rebuildRecipe = import ../lib/rebuild-recipe.nix { inherit lib; inherit (pkgs) runCommand python3; };
  appkitRebuild = pd: rebuildRecipe {
    pkg = pd.appkit;
    name = "AppKit";
    inherit (pd.appkit) ccLine;
    # headers added since the image was built get staged like the rest
    prepare = ''
      for h in $(find . -name '*.h' -not -path './staged/*'); do
        [ -e staged/AppKit/$(basename $h) ] || ln -s ../../$h staged/AppKit/
      done
    '';
    relinkCopies = [ "staged/AppKit" ];
  };
  # Ladybird browser port: its small dependencies, as pd.<target>.ladybird-<name>
  ladybirdDeps = callPackage ../pkgs/ladybird/deps.nix { inherit pkgs; };
  ladybirdExtraDeps = callPackage ../pkgs/ladybird/extra-deps.nix { inherit pkgs ladybirdDeps; openssl = self.opensslThreads; appkit = self.appkit-sdk; };
  args = { inherit pkgs lib self callPackage rebuildRecipe appkitRebuild ladybirdDeps ladybirdExtraDeps; };
in
# one file per area, each package still defined once for every target
import ./packages/base.nix args
// import ./packages/apple.nix args
// import ./packages/x11.nix args
// import ./packages/desktop.nix args
// import ./packages/gpu.nix args
// import ./packages/apps.nix args
