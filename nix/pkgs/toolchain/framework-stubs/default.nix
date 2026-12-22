# default.nix - stubs of the frameworks to compile and link against: the headers, and a tbd in place of each library
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# A stub has the package's paths, so a recipe takes it in place of the package. It is built from the headers and the
# checked-in export lists alone, so a change inside a framework does not rebuild what links it. update.sh makes the
# lists, check.nix compares them with the built packages. A target without lists gets the real packages.
{ lib, runCommand, writeText, python3, packages, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else if lib.hasPrefix "x86_64" targetTriple then "x86_64" else "none";
  srcRoot = ../../../../src;
  stub = name: package:
    let
      dir = ./lists + "/${name}";
      layout = map (lib.splitString "\t") (lib.filter (l: l != "" && !(lib.hasPrefix "#" l)) (lib.splitString "\n" (builtins.readFile (dir + "/layout"))));
      frameworkOf = s: let m = builtins.match "(.*/)?([^/]+)\\.framework(/.*)?" s; in if m == null then null else builtins.elemAt m 1;
      # the frameworks of this package that the named ones re-export, ld wants those too
      withReexports = names: map (x: x.key) (builtins.genericClosure {
        startSet = map (key: { inherit key; }) names;
        operator = { key }:
          let exports = dir + "/${arch}/${key}.exports"; in
          map (key: { inherit key; }) (lib.filter (n: n != null) (map
            (l: if lib.hasPrefix "# reexport-library: " l then frameworkOf l else null)
            (lib.optionals (builtins.pathExists exports) (lib.splitString "\n" (builtins.readFile exports)))));
      });
      # wanted: a test on the framework's name, lines outside of any framework stay
      make = suffix: wanted:
        let
          keep = s: let f = frameworkOf s; in f == null || wanted f;
          lines = lib.filter (l: keep (builtins.elemAt l 1) && (builtins.head l != "link" || keep (builtins.elemAt l 2))) layout;
          values = kind: map (l: builtins.elemAt l 2) (lib.filter (l: builtins.head l == kind) lines);
          from = tree: map (lib.removePrefix "${tree}:") (lib.filter (lib.hasPrefix "${tree}:") (values "header"));
          tree = root: files: lib.fileset.toSource { inherit root; fileset = lib.fileset.unions (map (f: root + "/${f}") files); };
          trees = lib.optional (from "src" != [ ]) "src=${tree srcRoot (from "src")}"
            ++ lib.optional (from "generated" != [ ]) "generated=${tree (dir + "/generated") (from "generated")}";
        in
        runCommand "puredarwin-${name}-stub${suffix}" { nativeBuildInputs = [ python3 ]; } ''
          python3 ${./build.py} ${writeText "layout" (lib.concatMapStrings (l: lib.concatStringsSep "\t" l + "\n") lines)} \
            ${if values "lib" == [ ] then "/var/empty" else tree dir (map (n: "${arch}/${n}.exports") (values "lib"))} \
            ${arch} $out ${lib.concatStringsSep " " trees}
        '';
    in
    if !(builtins.pathExists (dir + "/${arch}")) && lib.any (l: builtins.head l == "lib") layout then package // { only = _: package; }
    else make "" (_: true) // {
      isStub = true;
      # the named frameworks and what they re-export, so that a new export in another one rebuilds nothing here
      only = names: let all = withReexports names; in make "-some" (f: lib.elem f all);
    } // lib.optionalAttrs (lib.elem name [ "appFrameworks" "metalObjc" ] && package ? core) { core = make "-core" (f: !(lib.elem f package.appkitFrameworks)); };
in
lib.mapAttrs stub packages
