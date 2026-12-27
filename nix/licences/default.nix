# licences/default.nix - what an image ships under which licence, read from the packages themselves
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# Every package an image copies in, and every PureDarwin package those name as an input (static libraries
# linked into them), becomes a component: its name, version, meta.license, homepage, source URLs and
# patches. A package without meta.license takes the licence of the nixpkgs package it was built from.
# A component whose licence cannot be found is named in an evaluation warning.
#
#   licences  /usr/share/licenses for the image: per component its licence files and PACKAGE, the SPDX
#             texts under common/, PureDarwin's own under PureDarwin/, NOTICE and SOURCE at the top
#   sources   the exact sources and patches of every GPL and LGPL component, for publishing with a release
#             (see the README the bundle carries)
{ lib, pkgs, runCommand, python3, spdx-license-list-data, packages, name ? "image", version ? (import ../version.nix).release }:

let
  # PureDarwin's target packages, without the build tools it makes for the build host
  isPd = p: lib.isDerivation p && lib.hasPrefix "puredarwin-" (p.name or "")
    && !(lib.hasInfix "-native" (p.name or ""));
  # the derivations a package names among its attributes, failures skipped
  inputsOf = p:
    let
      vals = lib.concatMap (v: let r = builtins.tryEval v; in
        if !r.success then [ ] else if lib.isList r.value then r.value else [ r.value ])
        (lib.attrValues (p.drvAttrs or { }));
      ok = v: let r = builtins.tryEval (isPd v); in r.success && r.value;
    in lib.filter ok vals ++ (p.passthru.licenceComponents or [ ]);

  roots = lib.filter lib.isDerivation packages;
  closure = map (i: i.p) (builtins.genericClosure {
    startSet = map (p: { key = p.name; inherit p; }) roots;
    operator = i: map (p: { key = p.name; inherit p; }) (inputsOf i.p);
  });

  parsed = p: builtins.parseDrvName p.name;
  pnameOf = p: lib.removePrefix "puredarwin-" (p.pname or (parsed p).name);
  versionOf = p: toString (p.version or (parsed p).version);

  # a package that copies another names its source in passthru.licenceSource
  srcOf = p: let s = p.passthru.licenceSource or p.src or null; in if s == null then (lib.head ((p.srcs or [ ]) ++ [ null ])) else s;
  # a source or patch from the PureDarwin tree is copied on its own: as a path inside the flake source it
  # would make the image depend on the whole tree and rebuild on every commit
  treeRoot = toString ../..;
  inTree = x: builtins.isPath x && builtins.substring 0 (builtins.stringLength treeRoot + 1) (toString x) == treeRoot + "/";
  ownCopy = x: if inTree x then builtins.path { path = x; name = baseNameOf x; } else x;
  fetched = s: lib.isDerivation s && (s ? outputHash || s.drvAttrs ? outputHash);
  urlsOf = s:
    let try = v: let r = builtins.tryEval v; in if r.success && r.value != null then r.value else [ ];
        asList = v: if lib.isList v then v else [ v ];
    in lib.findFirst (l: l != [ ]) [ ] [
      (asList (try (s.urls or s.drvAttrs.urls or [ ])))
      (asList (try (s.url or s.drvAttrs.url or [ ])))
      (asList (try (s.gitRepoUrl or [ ])))
      (asList (try (s.meta.homepage or [ ])))
    ];

  # meta.license as a list of { spdx, name, url }
  licenceList = l:
    if l == null then [ ]
    else if lib.isList l then lib.concatMap licenceList l
    else if lib.isString l then [ { spdx = null; name = l; url = null; } ]
    else [ { spdx = l.spdxId or null; name = l.fullName or l.shortName or "unknown"; url = l.url or null; } ];

  # the nixpkgs package a component was built from: the longest leading part of its name that nixpkgs has,
  # with the same source archive name when both have one
  # an archive's name up to its version: mesa_26.1.6.orig.tar.xz -> mesa, Python-3.13.14.tar.xz -> python
  stem = n: let m = builtins.match "([^0-9]*[^-_.0-9])[-_.]?.*" n; in lib.toLower (if m == null then n else lib.head m);
  fromNixpkgs = p:
    let
      parts = lib.splitString "-" (pnameOf p);
      s = srcOf p;
      ourStem = if lib.isDerivation s then stem (s.name or "") else null;
      cands = lib.reverseList (lib.genList (i: lib.concatStringsSep "-" (lib.take (i + 1) parts)) (lib.length parts))
        ++ lib.optionals (ourStem != null) [ ourStem "${ourStem}3" ];
      lic = c:
        let r = builtins.tryEval (let q = pkgs.${c}; in
          if lib.isDerivation q && q.meta ? license
             && (ourStem == null || !(q ? src) || lib.elem (stem (q.src.name or "")) [ ourStem "source" ] || c == pnameOf p)
          then q.meta.license else null);
        in if r.success then r.value else null;
      hits = lib.filter (l: l != null) (map lic (lib.filter (c: pkgs ? ${c}) cands));
    in if hits == [ ] then null else lib.head hits;

  component = p:
    let
      s = srcOf p;
      # an unfree licence goes in passthru.unfreeLicense, nixpkgs refuses meta.license unfree without allowUnfree
      own = p.meta.license or p.passthru.unfreeLicense or null;
      licence = if own != null then own else if lib.isDerivation s then fromNixpkgs p else null;
      licences = licenceList licence;
    in {
      name = pnameOf p;
      fromPd = lib.hasPrefix "puredarwin-" (p.name or "");
      version = versionOf p;
      inherit licences;
      licenceFrom = if own != null then "meta" else if licence != null then "nixpkgs" else "none";
      homepage = let h = p.meta.homepage or null; in if lib.isList h then lib.head h else h;
      src = if s == null then null else "${ownCopy s}";
      srcName = if s == null then null else if lib.isDerivation s then s.name else baseNameOf (toString s);
      srcHash = if fetched s then (s.outputHash or s.drvAttrs.outputHash) else null;
      # what a package without a source of its own is made from
      inputs = if s == null then map pnameOf (inputsOf p) else [ ];
      # source from the PureDarwin tree: its SPDX headers say the licence
      tree = s != null && !(lib.isDerivation s);
      urls = if fetched s then urlsOf s else [ ];
      # sources a package built from several upstream trees names for their licence files
      extraSrcs = map (x: {
        src = toString (ownCopy x);
        name = lib.removeSuffix ".git" (baseNameOf (x.gitRepoUrl or x.name or "source"));
      }) (p.passthru.licenceSrcs or [ ]);
      # a patch given as a path (a file inside nixpkgs) is copied to the store, toString would drop it from the inputs
      patches = map (x: if builtins.isPath x then "${ownCopy x}" else toString x) (lib.filter (x: x != null) (p.patches or [ ]));
      copyleft = lib.any (l: l.spdx != null && lib.hasInfix "GPL" l.spdx
        || lib.hasInfix "GNU" l.name || lib.hasInfix "GPL" l.name) licences;
    };

  own = map component closure;
  byName = lib.listToAttrs (map (c: lib.nameValuePair c.name c) own);
  # a dylib made from a static archive and the like carry the licences of what they are made from
  inherited = c: if c.licences != [ ] || c.inputs == [ ] then c else
    let ls = lib.unique (lib.concatMap (n: byName.${n}.licences or [ ]) c.inputs); in
    c // { licences = ls; licenceFrom = if ls == [ ] then "none" else "inputs";
           copyleft = lib.any (n: byName.${n}.copyleft or false) c.inputs;
           # a source from the tree is scanned for its SPDX headers when the image is built
           tree = lib.any (n: byName.${n}.tree or false) c.inputs; };
  # a nixpkgs package of the same name as a PureDarwin one (vulkan-loader for Linux programs beside PD's own)
  # gets its own directory: <name>-nixpkgs
  pdNames = map (c: c.name) (lib.filter (c: c.fromPd) own);
  distinct = c: if !c.fromPd && lib.elem c.name pdNames then c // { name = "${c.name}-nixpkgs"; } else c;
  sorted = lib.sort (a: b: a.name < b.name) (map (c: distinct (inherited c)) own);
  unknown = lib.filter (c: c.licences == [ ] && !c.tree) sorted;
  components = lib.foldl' (acc: c: lib.warn "licences: no licence data for ${c.name} ${c.version}" acc) sorted unknown;
  copyleft = lib.filter (c: c.copyleft) components;

  json = builtins.toJSON components;
in
{
  inherit components;

  licences = runCommand "puredarwin-licences-${name}" {
    nativeBuildInputs = [ python3 ];
    inherit json;
    passAsFile = [ "json" ];
    spdx = "${spdx-license-list-data.text}/text";
    inherit version;
    apsl = ../../APPLE_LICENSE.txt;
    pdLicence = ../../PUREDARWIN_LICENSE.txt;
    drmDmaBufLicence = ../../LICENSES/BSD-2-Clause-Matt-Macy.txt;
  } ''
    python3 ${./licences.py} tree "$jsonPath" "$out/usr/share/licenses"
  '';

  # nix build .#image-wayland.sources: README and the build scripts at the top, sources/<component>/ below.
  # A release publishes the sources of all its images as one tarball (nix/release.nix)
  sources = runCommand "puredarwin-sources-${name}" {
    nativeBuildInputs = [ python3 ];
    json = builtins.toJSON copyleft;
    passAsFile = [ "json" ];
    buildScripts = lib.fileset.toSource {
      root = ../..;
      fileset = lib.fileset.unions [ ../../flake.nix ../../flake.lock ../../image.nix ../../build.nix ../../nix ];
    };
  } ''
    python3 ${./licences.py} sources "$jsonPath" "$out"
    tar --sort=name --mtime=@1 --owner=0 --group=0 -czf "$out/puredarwin-build-scripts.tar.gz" -C "$buildScripts" .
  '';
}
