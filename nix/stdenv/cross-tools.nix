# cross-tools.nix - PureDarwin's Linux hosted cctools and ld64 under the names nixpkgs' cc wrapper calls
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ runCommand
, runtimeShell
, targetPrefix
, darwinCrossToolchain
, nativeLd
}:

{
  cctools = runCommand "pd-cctools" {
    passthru = {
      version = "26.5";
      # nixpkgs asks for libtool as an output of its own, nothing in the bootstrap tools runs it
      libtool = runCommand "pd-cctools-no-libtool" { } "mkdir -p $out/bin";
    };
  } ''
    mkdir -p $out/bin
    for tool in ${darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-*; do
      name=''${tool##*/x86_64-apple-darwin20.4-}
      case $name in clang|clang++|ld) continue ;; esac
      ln -s $tool $out/bin/${targetPrefix}$name
      ln -s $tool $out/bin/$name
    done
  '';

  # a script, as ld looks for ld.real beside the path it was called by
  ld64 = runCommand "pd-ld64" {
    outputs = [
      "out"
      "lib"
    ];
    passthru.version = "26.5";
  } ''
    mkdir -p $out/bin $lib
    printf '#!%s\nexec %s "$@"\n' ${runtimeShell} ${nativeLd}/bin/ld > $out/bin/ld
    chmod +x $out/bin/ld
    ln -s ld $out/bin/${targetPrefix}ld
  '';
}
