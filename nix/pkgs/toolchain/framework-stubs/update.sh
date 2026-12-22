#!/usr/bin/env bash
# update.sh - makes the framework stubs' headers list and export lists again from the built packages
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# run from the PureDarwin root: update.sh ARCH [NAME...], every package without names
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
arch=${1:-x86_64}; shift || true
names=("$@")
if [ ${#names[@]} = 0 ]; then
  read -ra names <<< "$(nix eval --raw ".#pd.$arch.frameworkStubs" --apply 's: toString (builtins.attrNames s)')"
fi
tools=$(nix build --no-link --print-out-paths ".#pd.$arch.darwinCrossToolchain")/bin/$arch-apple-darwin20.4
for name in "${names[@]}"; do
  package=$(nix build --no-link --print-out-paths ".#pd.$arch.frameworkStubsCheck.packages.$name")
  python3 "$here/lists.py" update "$package" "$here/lists/$name" "$arch" "$tools-nm" "$tools-otool" "src=$here/../../../../src"
  echo "$name: done"
done
