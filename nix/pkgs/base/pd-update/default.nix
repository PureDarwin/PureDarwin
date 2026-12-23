# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pd-update, which switches a system with its tree in /nix/store to another generation, and its stream list.
# Store-layout images carry it (image.nix nixStore), the switch itself is the system's activate
{ lib, runCommand }:
let
  version = "0.2";
in
runCommand "puredarwin-pd-update-${version}" {
  inherit version;
  meta.license = with lib.licenses; [ mpl20 bsd2 ];
} ''
  mkdir -p $out/usr/sbin $out/etc $out/System/Library/LaunchDaemons
  substitute ${./pd-update.sh} $out/usr/sbin/pd-update --subst-var-by version ${version}
  chmod 555 $out/usr/sbin/pd-update
  cp ${./pd-update.conf} $out/etc/pd-update.conf
  # a switch the machine went down in is finished at the next boot
  cp ${./org.puredarwin.pd-update.plist} $out/System/Library/LaunchDaemons/org.puredarwin.pd-update.plist
''
