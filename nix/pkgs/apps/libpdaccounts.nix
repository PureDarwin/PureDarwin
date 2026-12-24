# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, corefoundation, libobjc
, src ? ../../../src/Userspace/Argon/loginwindow
, cryptoHeaders ? ../../../src/Libraries/CommonCrypto/include
, targetTriple ? "x86_64-apple-darwin20.4" }:

# pdaccounts.c as a dylib, so tools outside loginwindow check passwords against the same dslocal records:
# sshd dlopens it for pda_verify_password
stdenv.mkDerivation {
  pname = "puredarwin-libpdaccounts";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    $cc -isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2 -Wall \
      -I. -I${cryptoHeaders} -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
      -c pdaccounts.c -o pdaccounts.o
    $cc -isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -dynamiclib \
      -install_name /usr/lib/libpdaccounts.dylib -compatibility_version 1 -current_version 1 \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      pdaccounts.o -lCoreFoundation -lobjc -lSystem -o libpdaccounts.dylib
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 libpdaccounts.dylib "$out/usr/lib/libpdaccounts.dylib"
    install -Dm644 pdaccounts.h "$out/usr/include/pdaccounts.h"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin libpdaccounts: dslocal account records and their password check";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
