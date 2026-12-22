# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, automake
, perl
, autoconf
}:

stdenv.mkDerivation {
  pname = "puredarwin-automake";
  inherit (automake) version src;

  nativeBuildInputs = [ perl autoconf ];

  configurePhase = ''
    runHook preConfigure
    ./configure --prefix=/usr --datarootdir=/usr/share
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install DESTDIR="$out"
    # configure found perl, m4 and sh in this build's store, the guest has its own
    find "$out" -type f -exec sed -i -E \
      -e 's|/nix/store/[^/ ]*-perl-[^/ ]*/bin/perl|/usr/bin/perl|g' \
      -e 's|/nix/store/[^/ ]*-gnum4-[^/ ]*/bin/m4|/usr/bin/m4|g' \
      -e 's|/nix/store/[^/ ]*-bash-[^/ ]*/bin/(ba)?sh|/bin/sh|g' {} +
    if grep -rn "/nix/store/" "$out"; then
      echo "a script still points into the store" >&2
      exit 1
    fi
    runHook postInstall
  '';

  doCheck = false;
  dontFixup = true;

  meta = with lib; {
    description = "GNU Automake, installed for PureDarwin (pure Perl - no cross-compiling needed)";
    platforms = platforms.unix;
  };
}
