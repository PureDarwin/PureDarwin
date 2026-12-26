# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# hydra.nix - the flake's hydraJobs.
# what Hydra builds (hydra.lab004.dev, also the binary cache): the release images, named as nix/release.nix
# says, their sources and the sources tarball, the release-gate aggregate over both, and the checks
# that need no hardware. nix build .#hydraJobs.release.wayland
# perSystem: each system's outputs (nix/system), self: the flake, for the release stamp
{ lib, self, perSystem }:
let
  system = "x86_64-linux";
  out = perSystem.${system};
  inherit (out) pkgs;
  rel = import ./release.nix { inherit (pkgs) lib runCommand zstd; inherit self; };
  # image output -> release target name and architecture
  releases = {
    full = { image = "image"; arch = "x86_64"; };
    minimal = { image = "image-minimal"; arch = "x86_64"; };
    wayland = { image = "image-wayland"; arch = "x86_64"; };
    nvidia-580 = { image = "image-nvidia"; arch = "x86_64"; };
    arm64-virt-minimal = { image = "image-arm64-virt-minimal"; arch = "arm64"; };
    # the ThinkPad X13s, the arm64 laptop
    arm64-x13s = { image = "image-arm64-sc8280xp"; arch = "arm64"; };
  };
  releaseFiles = builtins.mapAttrs (target: r: rel.mkRelease {
    inherit target;
    inherit (r) arch;
    image = out.packages.${r.image};
  }) releases;
  # the systems a stream offers by name, to pdinstall --system and Install PureDarwin
  systems = {
    desktop = { image = out.packages.image-wayland; arch = "x86_64"; title = "The Argon desktop with its apps and the browser"; };
    nvidia = { image = out.packages.image-nvidia; arch = "x86_64"; title = "The desktop with NVIDIA's driver"; };
    minimal = { image = out.packages.image-minimal; arch = "x86_64"; title = "A text console with networking, ssh, sudo and nix"; };
  };
  # all release images' GPL and LGPL sources as the one puredarwin-<version>-sources.tar.zst
  sourcesTarball = rel.mkSourcesTarball (map (r: out.packages.${r.image}) (builtins.attrValues releases));
in
{
  release = releaseFiles;
  # the source of every GPL and LGPL component of each release image
  sources = builtins.mapAttrs (target: r: out.packages.${r.image}.sources) releases;
  sources-tarball = sourcesTarball;
  # the systems pd-update and the installer fetch, and the stream's index naming them. Whoever serves a stream
  # puts the files at its URL with tools/release/publish-channel.sh
  systems = builtins.mapAttrs (_: s: s.image.system) systems;
  channel.unstable = pkgs.callPackage ./channel.nix { } { stream = "unstable"; inherit systems; };
  # the Secure Boot release image with unsigned loaders, signed after the build with the release hardware
  # key (tools/release/tag-release.sh sign-sb). Present once nix/secureboot/PUREDARWIN.cer is committed
} // lib.optionalAttrs (out.packages ? image-sb-unsigned) {
  sb-unsigned = out.packages.image-sb-unsigned;
} // {
  # green only when every release image and the sources tarball build, a release waits for it
  release-gate = pkgs.releaseTools.aggregate {
    name = "puredarwin-release";
    constituents = builtins.attrValues releaseFiles ++ [ sourcesTarball ];
    meta.description = "The release images and their sources tarball";
  };
  checks = {
    inherit (out.legacyPackages.pd.wasm32) web-check web-check-gl wgsl-check;
    appkit-sdk = self.checks.${system}.appkit-sdk;
    appkit-sdk-arm64 = self.checks.${system}.appkit-sdk-arm64;
    framework-stubs = self.checks.${system}.framework-stubs;
  };
}
