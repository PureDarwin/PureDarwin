# licences/linux-firmware.nix - licence data for firmware taken from linux-firmware
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# WHENCE names the licence of each file. Given those licence files (and notices, as paths in the linux-firmware
# tree), this gives the attributes a firmware package adds to its runCommand: meta.license, and the files
# themselves, verbatim, for its directory in the image's licence tree.
{ lib, runCommand, linux-firmware }:

files: {
  meta.license = map (f: lib.licenses.unfreeRedistributableFirmware // {
    shortName = "linux-firmware-${baseNameOf f}";
    fullName = "Redistributable firmware licence, linux-firmware ${baseNameOf f}";
    url = "https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/${if lib.hasInfix "/" f then f else "LICENSES/${f}"}";
  }) (lib.filter (f: !(lib.hasInfix "/" f)) files);
  passthru.licenceSrcs = [
    (runCommand "linux-firmware" { } ''
      mkdir $out
      for f in ${lib.concatStringsSep " " files}; do
        if [ -e ${linux-firmware.src}/LICENSES/$f ]; then cp ${linux-firmware.src}/LICENSES/$f $out/
        else cp -L ${linux-firmware.src}/$f $out/
        fi
      done
    '')
  ];
}
