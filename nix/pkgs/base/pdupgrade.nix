# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

# pdupgrade and its helper, what an install drive upgrades 2026.12 and 2026.12.1 disks with
stdenv.mkDerivation {
  pname = "puredarwin-pdupgrade";
  version = "0.1";

  src = ../../../src/Userspace/CLI/Disk/pdupgrade;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2 -Wall -c main.c files.c switch.c table.c
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-Z -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      -o pdupgradehelper main.o files.o switch.o table.o -lSystem
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm555 pdupgradehelper $out/usr/libexec/pdupgradehelper
    install -Dm555 pdupgrade.sh $out/sbin/pdupgrade
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "Upgrade of disks from before the store layout, keeping the files on them";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
