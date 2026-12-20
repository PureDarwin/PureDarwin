# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, python3, darwinCrossToolchain, nativeLd, appleSdk, libSystem, security, corefoundation
, src ? ../../../src/Tests/appinstall
, appinstallSrc ? ../../../src/Userspace/Argon/AppInstall
, targetTriple ? "x86_64-apple-darwin20.4" }:

# pdaitest and vmtest.sh: what the install helper tests run in a VM (tests/appinstall/vmtest.sh)
stdenv.mkDerivation {
  pname = "puredarwin-appinstall-test";
  version = "0.1";
  inherit src;
  nativeBuildInputs = [ python3 ];
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cp ${appinstallSrc}/pdai.c ${appinstallSrc}/pdai.h .
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot "$SDK" -mmacosx-version-min=26.5 -fblocks -Wall -O1 \
      -I. -I${libSystem}/usr/include -I${corefoundation}/include \
      -F${security}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      pdaitest.c pdai.c -framework Security -lSystem -o pdaitest
    python3 mkfixtures.py fixtures
    runHook postBuild
  '';

  installPhase = ''
    install -Dm755 pdaitest $out/usr/local/bin/pdaitest
    install -Dm644 fixtures/TestX.xip $out/usr/local/share/appinstall/TestX.xip
    install -Dm644 fixtures/TestZ.zip $out/usr/local/share/appinstall/TestZ.zip
    install -Dm755 drive.py $out/usr/local/share/appinstall/drive.py
    install -Dm755 vmtest.sh $out/usr/local/share/appinstall/vmtest.sh
  '';

  meta.platforms = lib.platforms.unix;
}
