# Copyright (c) 2026 Tristan Ross, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
, nativeLd
, libSystem
, appFrameworks
, src
}:

let
  gss = "${appFrameworks}/System/Library/Frameworks/GSS.framework";
in
stdenv.mkDerivation {
  pname = "puredarwin-kerberos";
  version = "0.1";
  inherit src;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    mkdir include
    ln -s ${gss}/Headers include/GSS
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -dynamiclib Kerberos.c \
      -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -Iinclude \
      -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -Wl,-reexport_library,${gss}/Versions/A/GSS -lSystem \
      -Wl,-install_name,/System/Library/Frameworks/Kerberos.framework/Versions/A/Kerberos \
      -compatibility_version 5 -current_version 5 \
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
