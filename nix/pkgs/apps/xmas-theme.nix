# xmas-theme.nix - the optional PureDarwin Xmas theme as one archive with its install and uninstall scripts,
# a tribute to PureDarwin Xmas (2008-12-26). Not part of any image.
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ lib, runCommand, version ? "2026.12.26" }:

let
  dir = ../../../src/Userspace/Themes/PureDarwinXmas;
  name = "puredarwin-xmas-theme-${version}";
in
runCommand name {
  meta.license = with lib.licenses; [ mpl20 bsd2 ];
} ''
  stage=$TMPDIR/${name}
  mkdir -p "$stage" $out
  cp -R "${dir}/PureDarwin Xmas.theme" "$stage/"
  install -m755 ${dir}/install.sh ${dir}/uninstall.sh "$stage/"
  chmod -R u+w,a+rX "$stage"
  # fixed owners, order and times, so the archive is the same on every build
  tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -C $TMPDIR -cf - ${name} | gzip -9n > $out/${name}.tar.gz
''
