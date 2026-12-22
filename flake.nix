{
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";
    iig-tools.url = "github:PureDarwin/iig-tools";
    kc-tools.url = "github:PureDarwin/kc-tools/xnu-12377";
    # kc-tools and xnu-loader pin the same nixpkgs revision, sharing the node evaluates it once
    kc-tools.inputs.nixpkgs.follows = "xnu-loader/nixpkgs";
    xnu-loader.url = "github:PureDarwin/xnu-loader/xnu-12377";
    # the interim corecrypto fork, the submodule at external/corecrypto
    self.submodules = true;
    corecrypto-src = {
      url = "path:./external/corecrypto";
      flake = false;
    };
    # the MOK key pair that signs Secure Boot images, a placeholder until a build overrides it with
    # --override-input pd-sb-key path:/path/to/keydir, see nix/secureboot/no-key/README
    pd-sb-key = { url = "path:./nix/secureboot/no-key"; flake = false; };
  };

  outputs = { self, nixpkgs, iig-tools, kc-tools, xnu-loader, corecrypto-src, pd-sb-key }:
    let
      lib = nixpkgs.lib;
      systems = [ "x86_64-linux" "x86_64-darwin" "aarch64-linux" "aarch64-darwin" ];
      forAllSystems = lib.genAttrs systems;
      # what every system shares: the source filters, the source trees and the kext source slices (nix/system/shared.nix)
      shared = import ./nix/system/shared.nix { inherit lib corecrypto-src; };
      # one system's outputs (nix/system/default.nix)
      mkSystem = import ./nix/system {
        inherit lib nixpkgs self iig-tools kc-tools xnu-loader corecrypto-src pd-sb-key shared;
      };
      # one mkSystem per system, shared by every output below, each output calling mkSystem again evaluated the
      # whole system once more
      perSystem = forAllSystems mkSystem;
    in {
      packages = builtins.mapAttrs (_: s: s.packages) perSystem;
      legacyPackages = builtins.mapAttrs (_: s: s.legacyPackages) perSystem;
      apps = builtins.mapAttrs (_: s: s.apps) perSystem;
      devShells = builtins.mapAttrs (_: s: s.devShells) perSystem;

      # nix flake check, or one at a time: nix build .#checks.x86_64-linux.appkit-sdk
      checks.x86_64-linux = {
        # the AppKit SDK stub's export list against the built AppKit, so the stub cannot drift from the framework
        appkit-sdk = perSystem.x86_64-linux.legacyPackages.pd.x86_64.appkit-sdk-check;
        appkit-sdk-arm64 = perSystem.x86_64-linux.legacyPackages.pd.arm64.appkit-sdk-check;
        # the other frameworks' stubs against the built ones
        framework-stubs = perSystem.x86_64-linux.legacyPackages.pd.x86_64.frameworkStubsCheck;
      };

      # what Hydra builds, the release images, their sources and the release gate (nix/hydra.nix)
      hydraJobs = import ./nix/hydra.nix { inherit lib self perSystem; };
    };
}
