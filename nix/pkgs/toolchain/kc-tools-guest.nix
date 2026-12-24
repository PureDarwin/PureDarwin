# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, runCommand
, cmake
, ninja
, darwinCrossToolchain
, nativeLd
, libSystem
, kcToolsSrc
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  systemKext = import ../../lib/system-kext.nix { inherit runCommand; };
in
stdenv.mkDerivation {
  pname = "puredarwin-kc-tools-guest";
  version = "0.1";

  src = kcToolsSrc;

  nativeBuildInputs = [ cmake ninja ];

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    cmake -B build -G Ninja \
      -DCMAKE_SYSTEM_NAME=Darwin \
      -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
      -DCMAKE_C_COMPILER=${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -DCMAKE_AR=${darwinCrossToolchain}/bin/${targetTriple}-ar \
      -DCMAKE_RANLIB=${darwinCrossToolchain}/bin/${targetTriple}-ranlib \
      -DCMAKE_C_FLAGS="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include" \
      -DCMAKE_EXE_LINKER_FLAGS="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem" \
      -DCMAKE_INSTALL_PREFIX=/usr \
      -DCMAKE_BUILD_TYPE=Release

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    DESTDIR="$out" ninja -C build install

    mkdir -p "$out/usr/sbin"
    install -m 555 ${./pd-rebuild-kc.sh} "$out/usr/sbin/pd-rebuild-kc"
    # the bundles that name the kernel's interfaces, which no kext package has
    cp -R ${systemKext}/System "$out/"

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "kc-tools (kc-builder, prelink-builder) built to run on PureDarwin, plus pd-rebuild-kc";
    platforms = platforms.unix;
  };
}
