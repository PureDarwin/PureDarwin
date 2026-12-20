# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# default.nix - one system's outputs. The scope s is every binding of every part below plus what the flake
# passes in, each part takes s and names what it reads from it. Called once per system by flake.nix, so only
# what depends on the system lives here, the rest is in shared.nix and evaluated once.
{ lib, nixpkgs, self, iig-tools, kc-tools, xnu-loader, corecrypto-src, pd-sb-key, shared }:
system:
let
  s = shared // {
    inherit lib nixpkgs self iig-tools kc-tools xnu-loader corecrypto-src pd-sb-key system;
  }
  # the package set with the SDK, the source trees and the cross toolchains
  // import ./toolchain.nix s
  # the x86_64 desktop and graphics stack, Xorg, GTK, mesa, apps and xfce
  // import ./desktop.nix s
  # the PureDarwin package sets by target
  // import ./pd-sets.nix s
  # the arm64 and armv6 builds
  // import ./arm64.nix s
  # the base system frameworks and daemons
  // import ./base.nix s
  # the kernel, the xnu headers and the kexts
  // import ./kernel.nix s
  # the drm-kmod trees, drm kexts and GPU firmware
  // import ./drm.nix s
  # riscv64, the image contents, probe and arm64 package sets
  // import ./images.nix s
  # the dev shell and the GPU, Secure Boot and NVIDIA images
  // import ./gpu-images.nix s
  # PDPolyglot for arm64 programs on x86_64
  // import ./pdpolyglot-a64.nix s;
in
import ./outputs.nix s
