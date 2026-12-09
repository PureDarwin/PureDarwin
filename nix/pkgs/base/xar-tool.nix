# xar-tool.nix - the xar command, linked against the system's libxar.1.dylib as macOS ships it
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, targetTriple ? "x86_64-apple-darwin20.4"
, version
# the static build, which keeps the command's object and man page, and the dylib it links instead
, xarStatic
, xarDylib
}:

stdenv.mkDerivation {
  pname = "puredarwin-xar";
  inherit version;
  dontUnpack = true;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${xarDylib}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${xarStatic}/share/xar/xar.o -lxar -lSystem -o xar
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 xar $out/usr/bin/xar
    install -Dm644 ${xarStatic}/share/man/man1/xar.1 $out/usr/share/man/man1/xar.1
    install -Dm644 ${xarStatic}/share/xar/LICENSE $out/usr/share/licenses/xar/LICENSE
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "The xar archiver command, over libxar.1.dylib";
    license = lib.licenses.bsd3;
    platforms = lib.platforms.unix;
  };
}
