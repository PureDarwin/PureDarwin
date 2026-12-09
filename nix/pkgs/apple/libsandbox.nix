# Copyright (c) 2026 Tristan Ross, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
, libSystem
, src
}:

stdenv.mkDerivation {
  pname = "puredarwin-libsandbox";
  version = "1";
  inherit src;
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    sdk="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    "$cc" -isysroot "$sdk" -I${libSystem}/usr/include \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -fuse-ld=${nativeLd}/bin/ld -dynamiclib -nostdlib \
      -Wl,-install_name,/usr/lib/libsandbox.1.dylib \
      -Wl,-compatibility_version,1.0.0 -Wl,-current_version,1.0.0 \
      -Wl,-unexported_symbol,_sbpl_compile -Wl,-unexported_symbol,_sbpl_read_file \
      -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      compiled_profile.c sbpl.c -lSystem -o libsandbox.1.dylib
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 libsandbox.1.dylib "$out/usr/lib/libsandbox.1.dylib"
    ln -s libsandbox.1.dylib "$out/usr/lib/libsandbox.dylib"
    runHook postInstall
  '';
}
