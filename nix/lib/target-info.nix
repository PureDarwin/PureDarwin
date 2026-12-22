# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
targetTriple:

let
  match = builtins.match "([^-]+)-.*" targetTriple;
  arch =
    if match == null
    then throw "target-info: cannot parse target triple ${targetTriple}"
    else builtins.head match;
in {
  inherit arch;
  mesonCpuFamily = if arch == "arm64" then "aarch64" else arch;
  mesonCpu = arch;
  mesonEndian = "little";
  mesonPlatformCArgs = if arch == "arm64" then "'-DXNU_PLATFORM_MacOSX=1', " else "";
  clangTarget = "${arch}-apple-macosx26.5";
  # Rust's and GN's names for the cpu, for Ladybird and Skia
  rustTarget = "${if arch == "arm64" then "aarch64" else arch}-apple-darwin";
  gnCpu = if arch == "x86_64" then "x64" else arch;
}
