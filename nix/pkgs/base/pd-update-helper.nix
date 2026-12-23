# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

# pdupdatehelper, what activate and install-boot need beside a shell: a lock, the ESP, a swap of two FAT directories
stdenv.mkDerivation {
  pname = "puredarwin-pd-update-helper";
  version = "0.1";

  src = ../../../src/Userspace/CLI/System/pdupdatehelper;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2 -Wall -c pdupdatehelper.c -o pdupdatehelper.o
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-Z -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      -o pdupdatehelper pdupdatehelper.o -lSystem
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm555 pdupdatehelper $out/usr/libexec/pdupdatehelper
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "The lock and the EFI system partition steps of pd-update";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
