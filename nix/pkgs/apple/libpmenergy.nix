# Copyright (c) 2026 Tristan Ross, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
}:

stdenv.mkDerivation {
  pname = "puredarwin-libpmenergy";
  version = "2.0.0";
  dontUnpack = true;
  dontFixup = true;

  # Some Electron builds require these install names but import no symbols
  # from either library. Programs that need the private energy APIs still fail to bind.
  buildPhase = ''
    runHook preBuild
    for name in libpmenergy libpmsample; do
      ${darwinCrossToolchain}/bin/${targetTriple}-clang \
        -fuse-ld=${nativeLd}/bin/ld -dynamiclib -nostdlib \
        -mmacosx-version-min=26.5 \
        -Wl,-install_name,/usr/lib/$name.dylib \
        -Wl,-compatibility_version,1.0.0 -Wl,-current_version,2.0.0 \
        -x c /dev/null -o "$name.dylib"
    done
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 -t "$out/usr/lib" libpmenergy.dylib libpmsample.dylib
    runHook postInstall
  '';
}
