# check.nix - fails when a framework stub and the built package disagree, or a library lacks its compatibility version
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Nothing links against this derivation, so it may depend on the packages. Fix a failure with update.sh
{ lib, runCommand, python3, darwinCrossToolchain, packages, others ? [ ], stubs, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  tools = "${darwinCrossToolchain}/bin/${targetTriple}";
in
runCommand "puredarwin-framework-stubs-check" { nativeBuildInputs = [ python3 ]; } ''
  status=0
  ${lib.concatStringsSep "\n" (lib.mapAttrsToList (name: package: lib.optionalString (stubs.${name} ? isStub) ''
    echo "${name}:"
    python3 ${./lists.py} check ${package} ${./lists + "/${name}"} ${arch} ${tools}-nm ${tools}-otool ${stubs.${name}} || status=1
  '') packages)}
  # others: packages without a stub whose libraries apps link too
  python3 ${./versions.py} ${./versions.txt} ${toString (lib.attrValues packages ++ others)} || status=1
  [ $status = 0 ] && touch $out
''
