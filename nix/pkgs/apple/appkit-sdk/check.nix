# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# check.nix - fails when the AppKit SDK stub's export list and the built AppKit dylib disagree: the list made again
# from the dylib must match the checked-in one line for line, and the stub's headers must be the framework's.
# This derivation depends on the dylib, nothing links against it. Fix a failure with nix/pkgs/toolchain/link-stubs/update.sh
{ runCommand, python3, darwinCrossToolchain, appkit, appkit-sdk, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  tools = "${darwinCrossToolchain}/bin/${targetTriple}";
  fw = "System/Library/Frameworks/AppKit.framework/Versions/A";
in
runCommand "puredarwin-appkit-sdk-check" { nativeBuildInputs = [ python3 ]; } ''
  python3 ${./appkit-sdk.py} exports ${tools}-nm ${tools}-otool ${appkit}/${fw}/AppKit > built.exports
  if ! diff -u ${appkit-sdk.exportsList} built.exports; then
    echo "AppKit.${appkit-sdk.arch}.exports and the built AppKit disagree (- the list, + the dylib), run nix/pkgs/toolchain/link-stubs/update.sh"
    exit 1
  fi
  if ! diff -r ${appkit}/${fw}/Headers ${appkit-sdk}/${fw}/Headers; then
    echo "the AppKit SDK stub's headers are not the framework's"
    exit 1
  fi
  echo "AppKit SDK stub (${appkit-sdk.arch}): $(grep -vc '^#' built.exports) exports and the headers match the built AppKit"
  touch $out
''
