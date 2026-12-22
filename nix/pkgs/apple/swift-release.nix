# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# The Swift release every Swift recipe builds from. A version bump changes this file only
rec {
  version = "6.4.4";
  tag = "swift-${version}-RELEASE";

  # swift.org's prebuilt host toolchain, the mac installer serves both architectures
  toolchainHashes = {
    x86_64-linux = "sha256-1Dxc11YoQRe2F//Hor+iYgc8J3frE8Ju9fL8aLbijvY=";
    aarch64-linux = "sha256-fDyWazHZTib1Js9H2TCykV98EBnhCQqEBRsC6uaJwhE=";
    macos = "sha256-jsuRSu6YbqBHdthFoclAkpP/El4hKUV2O7aJB1bABeE=";
  };

  sources = fetchFromGitHub:
    let
      swiftlang = repo: rev: hash: fetchFromGitHub { owner = "swiftlang"; inherit repo rev hash; };
    in
    {
      swift = swiftlang "swift" tag "sha256-lfgmY0h9E0gZnEprciLF2O+Nr6HUPFrWUpLiBbQtrMw=";
      foundation = swiftlang "swift-foundation" tag "sha256-hQyqjUmxNR9jQQj5lvhpLpCxJ3jLou1JzR4xHDObcA0=";
      foundationIcu = swiftlang "swift-foundation-icu" tag "sha256-+Syca40t4KYTs6Y0qgfntziUebEmHdq1tNNbLau4bwc=";
      stringProcessing = swiftlang "swift-experimental-string-processing" tag "sha256-cze1PkEMYui51/HzULfbsQwPinsj8wkQOQGKJ5yOOb8=";

      # the swift-collections release this swift-foundation asks for
      collections = fetchFromGitHub {
        owner = "apple";
        repo = "swift-collections";
        rev = "1.1.6";
        hash = "sha256-+f9Azcl+NbDvxlMsX0UbT3n87aYaBR1Kjp3rDqoLgkA=";
      };

      # older releases with sources the current one no longer has, a version bump leaves these alone
      swift54 = fetchFromGitHub {
        owner = "swiftlang";
        repo = "swift";
        rev = "swift-5.4.3-RELEASE";
        sparseCheckout = [ "stdlib/public/Darwin" "stdlib/public/SwiftShims" ];
        hash = "sha256-9hXo8I4QAGWJ4ZXIfBtTExQ9+IBmVxeKuyC6guDW9t0=";
      };
      swift59 = fetchFromGitHub {
        owner = "swiftlang";
        repo = "swift";
        rev = "swift-5.9-RELEASE";
        sparseCheckout = [ "stdlib/public/Platform" ];
        hash = "sha256-wpMJ9jS/SYrYOyoEj/vIedDPF4urM4cG0TKBUqL3K9w=";
      };
    };
}
