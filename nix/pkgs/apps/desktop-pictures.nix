# desktop-pictures.nix - the Dock's desktop pictures, rendered at build time from the gradients render.html previews
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ lib, runCommand, python3, width ? 2560, height ? 1600 }:

let
  dir = ../../../src/Userspace/Argon/Dock/DesktopPictures;
in
runCommand "puredarwin-desktop-pictures" {
  nativeBuildInputs = [ (python3.withPackages (p: [ p.pillow p.numpy ])) ];
  meta.license = with lib.licenses; [ mpl20 bsd2 ];
} ''
  python3 ${dir}/render.py ${dir}/gradients.js $out ${toString width} ${toString height}
''
