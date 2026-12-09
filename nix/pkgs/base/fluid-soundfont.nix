# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ lib, stdenvNoCC, fetchurl }:

# Frank Wen's Fluid (R3) General MIDI SoundFont, the bank AudioToolbox's DLS synth plays when an app loads
# none. Frank Wen released it under the MIT licence in 2008 (COPYING and README in the release, archived
# beside this file). The release is the fluid-soundfont 3.1 tarball Debian carries as its original source.
# FluidR3_GS.sf2, the small GS supplement, is not installed
stdenvNoCC.mkDerivation {
  pname = "puredarwin-fluid-soundfont";
  version = "3.1";

  src = fetchurl {
    url = "https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont_3.1.orig.tar.gz";
    sha256 = "2621acaa1c78e4abdb24bdd163230cc577e61276936d6aa6e3180582142f0343";
  };

  dontConfigure = true;
  dontBuild = true;

  installPhase = ''
    runHook preInstall
    # the licence shipped is the one archived here, a different release text stops the build
    cmp COPYING ${./fluid-soundfont/COPYING}
    cmp README ${./fluid-soundfont/README}
    banks=$out/System/Library/Audio/Sounds/Banks
    install -Dm644 FluidR3_GM.sf2 $banks/FluidR3_GM.sf2
    install -Dm644 COPYING $banks/FluidR3_GM-COPYING.txt
    install -Dm644 README $banks/FluidR3_GM-README.txt
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Fluid (R3) General MIDI SoundFont, the DLS synth's default bank";
    homepage = "https://packages.debian.org/source/sid/fluid-soundfont";
    license = lib.licenses.mit;
    platforms = lib.platforms.all;
  };
}
