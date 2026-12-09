# nvidia-linux-root-closure.nix - every package whose store paths nvidia-linux-root copies into the image
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# Taken from the built root's closure (nix path-info -r, 2026-12-05), so each becomes a licence component and
# the GPL and LGPL ones go into the published sources. The root's build fails when its closure holds a store
# path whose name is not one of these (in any output), so a nixpkgs bump cannot add one unlisted.
{ gcc-unwrapped, glibc, hwdata, libdrm, libepoxy, libffi, libglvnd, libidn2, libpciaccess, libunistring, libva
, libx11, libxau, libxcb, libxdmcp, libxext, libxfixes, libgbm, wayland
# the ones nvidia-linux-root names itself, as it builds them
, pdnvvk, virglrenderer, vulkan-loader, vulkan-tools
}:

map (pkg: { name = pkg.name; inherit pkg; }) [
  # libidn2 is a copy without bootstrap references, its out is the package built from source
  gcc-unwrapped glibc hwdata libdrm libepoxy libffi libglvnd libidn2.out libpciaccess libunistring libva
  libx11 libxau libxcb libxdmcp libxext libxfixes libgbm wayland
  pdnvvk virglrenderer vulkan-loader vulkan-tools
]
# glibc's libgcc_s, from the bootstrap gcc of the same release and source
++ [ { name = "x${gcc-unwrapped.name}"; pkg = gcc-unwrapped; } ]
