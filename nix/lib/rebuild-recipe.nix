# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# rebuild-recipe.nix - the compile and link commands of a framework's nix build, and a dev bundle that replays them in a PD VM
# dev only: nix stays the build, this records what the build ran so pd-rebuild can redo it with the image's clang and ld
{ lib, runCommand, python3 }:

{ pkg
  # the framework name pd-rebuild is called with
, name
  # the exact line of the package's buildPhase that sets its compiler, swapped for a recorder
, ccLine
  # shell run in the source dir before each replay, e.g. to restage headers
, prepare ? ""
  # dirs of the build tree whose files are copies of sources, turned into links so edits reach them
, relinkCopies ? [ ]
}:

let
  bundleRoot = "/usr/local/pd-dev/${name}";

  # the package's own build with every compile and the link recorded, not run
  recorded = pkg.overrideAttrs (old: {
    pname = "${old.pname or name}-rebuild-recipe";
    nativeBuildInputs = (old.nativeBuildInputs or [ ]) ++ [ python3 ];
    buildPhase = ''
      export PD_RECORD_DIR=$NIX_BUILD_TOP/pd-record
      mkdir -p $PD_RECORD_DIR
      ${ccLine}
      export PD_REAL_CC=$cc
    '' + builtins.replaceStrings [ ccLine ] [ "cc='python3 ${./rebuild-recorder.py}'" ] old.buildPhase;
    installPhase = ''
      mkdir -p $out/recipe $out/tree
      python3 ${./rebuild-recipe.py} record "$PD_RECORD_DIR" "$PWD" $out/recipe
      # the build tree as the commands saw it, without the stand-in objects
      tar -C "$PWD" --exclude=./objs --exclude='*.o' --exclude='*.o.log' --exclude='*.o.ok' -cf - . | tar -C $out/tree -xf -
    '';
    dontFixup = true;
    passthru = { };
  });
in
assert lib.assertMsg (lib.hasInfix (builtins.unsafeDiscardStringContext ccLine) (builtins.unsafeDiscardStringContext pkg.buildPhase)) "rebuild-recipe: ${name}'s buildPhase has no line '${ccLine}'";
{
  # compile_commands.json and link.json with nix store paths, as the build ran them
  recipe = runCommand "${name}-rebuild-recipe" { } ''
    mkdir -p $out
    cp ${recorded}/recipe/compile_commands.json ${recorded}/recipe/link.json $out/
  '';

  # sources, the store inputs the image does not carry, and build.sh with paths moved to the image
  devBundle = runCommand "puredarwin-${lib.toLower name}-dev-bundle-${pkg.version or "0"}" {
    nativeBuildInputs = [ python3 ];
    PD_REBUILD_SCRIPT = ./pd-rebuild.sh;
    # it carries the package's sources and inputs, so it carries their licences
    passthru.licenceComponents = [ pkg ];
  } ''
    python3 ${./rebuild-recipe.py} bundle ${recorded} $out ${bundleRoot} ${lib.escapeShellArg name} \
      ${lib.escapeShellArg prepare} ${lib.escapeShellArgs relinkCopies}
  '';
}
