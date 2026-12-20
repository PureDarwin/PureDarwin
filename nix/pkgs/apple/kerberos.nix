# Copyright (c) 2026 Tristan Ross, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
, src
}:

stdenv.mkDerivation {
  pname = "puredarwin-kerberos";
  version = "0.1";
  inherit src;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -dynamiclib Kerberos.c \
      -Wl,-install_name,/System/Library/Frameworks/Kerberos.framework/Versions/A/Kerberos \
      -o Kerberos
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    framework="$out/System/Library/Frameworks/Kerberos.framework"
    install -Dm755 Kerberos "$framework/Versions/A/Kerberos"
    ln -s A "$framework/Versions/Current"
    ln -s Versions/Current/Kerberos "$framework/Kerberos"
    runHook postInstall
  '';

  dontFixup = true;
}
