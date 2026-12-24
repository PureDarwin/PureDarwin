# channel.nix - a release stream's index, the files pd-update and pdinstall read below /etc/pd-update.conf's URL
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   <flavour>   the store path of that flavour's latest system, for pd-update switch
#   systems     all of them, "name arch path bytes title" per line, what the installer offers. bytes is what the
#               system's closure takes installed
#
# systems: name -> { image, arch, title }, an image with a store-layout system. Served as text files, any HTTP server does
{ lib, runCommand, closureInfo }:
{ stream, systems }:
runCommand "puredarwin-channel-${stream}" { } ''
  mkdir -p $out/nix-support
  echo "# name arch system bytes title" > $out/systems
  ${lib.concatStrings (lib.mapAttrsToList (name: s: ''
    echo ${s.image.system} > "$out/$(cat ${s.image.system}/flavour)"
    echo "${name} ${s.arch} ${s.image.system} $(cat ${closureInfo { rootPaths = [ s.image.system ]; }}/total-nar-size)" \
      ${lib.escapeShellArg s.title} >> $out/systems
  '') systems)}
  for f in $out/*; do
    [ ! -f "$f" ] || echo "file channel $f" >> $out/nix-support/hydra-build-products
  done
''
