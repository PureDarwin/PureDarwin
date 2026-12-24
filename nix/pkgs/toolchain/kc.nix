# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, kcTools
, kernel
, runCommand
, perl
, kexts
# out-of-tree kexts, by bundle name, linked into an auxiliary KC against this boot KC
, auxKexts ? [ ]
# boot KC kexts left out, for images where an aux kext drives the same device
, excludeKexts ? [ ]
# boot KC kexts added after the shared list, for images that carry a driver the others do not
, extraKexts ? [ ]
}:

let
  kextList = lib.subtractLists excludeKexts (import ../../lib/kc-kexts.nix) ++ extraKexts;
  systemKext = import ../../lib/system-kext.nix { inherit runCommand; };
in
stdenv.mkDerivation {
  pname = "puredarwin-kc";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    # The kernel derivation contains the linked kernel only. The codeless
    # KPI bundles are required for dependency resolution (for example
    # com.apple.kpi.bsd -> BSDKernel.kext).
    KERNEL_EXTS=${systemKext}/System/Library/Extensions/System.kext/PlugIns
    # an image blanks the store paths in the files it ships. The collection's ID is a hash of them, so it is made
    # from the same bytes, which also keeps the sources those paths name out of the image
    mkdir -p tree/usr/include
    cp -R ${kexts}/System tree/
    chmod -R u+w tree
    cp -R ${kernel}/System tree/
    chmod -R u+w tree
    ${perl}/bin/perl ${../../image/strip-store-paths.pl} tree
    KEXTS=$PWD/tree/System/Library/Extensions

    # The kernel binary's filename depends on which build variant xnu was
    # configured for (RELEASE -> kernel, DEBUG -> kernel.debug, etc.) -
    # pick whichever one is actually present rather than hardcoding it.
    KERNEL_BIN=$(ls tree/System/Library/Kernels/kernel* | head -n1)

    codeless=()
    for p in "$KERNEL_EXTS"/*.kext; do codeless+=( -codeless "$p" ); done

    # out-of-tree kexts go into an auxiliary KC linked against this one
    aux=(${lib.concatMapStringsSep " " (k: "-aux-kext \"$KEXTS/" + k + "\"") auxKexts}${lib.optionalString (auxKexts != [ ]) " -aux-o aux.kc"})

    ${kcTools}/bin/kc-builder \
      -kernel "$KERNEL_BIN" \
${lib.concatMapStringsSep "\n" (k: "      -kext \"$KEXTS/" + k + "\" \\") kextList}
      "''${codeless[@]}" \
      "''${aux[@]}" \
      -o kernel
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out
    cp kernel $out/kernel
    ${lib.optionalString (auxKexts != [ ]) "cp aux.kc $out/aux.kc"}
    runHook postInstall
  '';

  # what pd-rebuild-kc has to put in for the same kernel, and what checks that it does
  passthru = { inherit kcTools; kexts = kextList; };

  meta = with lib; {
    description = "PureDarwin boot kernel collection (kernel + kexts fileset), assembled by kc-tools' kc-builder";
    platforms = platforms.unix;
  };
}
