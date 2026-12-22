# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# patch(1) from Apple's patch_cmds, BSD. MacPorts applies its patches with patch -t, which toybox does not know
{ stdenv
, lib
, fetchzip
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation rec {
  pname = "puredarwin-patch";
  version = "75";
  src = fetchzip {
    url = "https://github.com/apple-oss-distributions/patch_cmds/archive/refs/tags/patch_cmds-${version}.tar.gz";
    sha256 = "01ldnv5dvd350q24fbh5gxqz71yhqw00ar597p3rgxpfpdbc90jy";
  };

  buildPhase = ''
    runHook preBuild
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $SDK -mmacosx-version-min=26.5 -O2 -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      patch/*.c -lSystem -o patch.bin
    runHook postBuild
  '';

  # toybox keeps its own in /bin
  installPhase = ''
    runHook preInstall
    install -Dm755 patch.bin $out/usr/bin/patch
    install -Dm644 patch/patch.1 $out/usr/share/man/man1/patch.1
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Apple's patch for PureDarwin";
    homepage = "https://github.com/apple-oss-distributions/patch_cmds";
    license = [ lib.licenses.bsd2 lib.licenses.bsd3 lib.licenses.apple-psl10 ];
    platforms = lib.platforms.unix;
  };
}
