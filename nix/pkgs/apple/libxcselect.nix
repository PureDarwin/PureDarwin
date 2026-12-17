# libxcselect.nix - libxcselect.dylib with the xcrun and xcode-select tools over it
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, targetTriple ? "x86_64-apple-darwin20.4"
, src
}:

stdenv.mkDerivation {
  pname = "puredarwin-libxcselect";
  version = "1";
  inherit src;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -O2 -Wall -D_DARWIN_C_SOURCE"
    LDFLAGS="-isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5"
    $CC $CFLAGS -I${libSystem}/usr/include -c xcselect.c -o xcselect.o
    $CC $LDFLAGS -dynamiclib -install_name /usr/lib/libxcselect.dylib -compatibility_version 1.0.0 -current_version 1.0.0 \
      xcselect.o -lSystem -o libxcselect.dylib
    for t in xcrun xcode-select; do
      $CC $CFLAGS -I${libSystem}/usr/include -c $t.c -o $t.o
      $CC $LDFLAGS -Wl,-dylinker_install_name,/usr/lib/dyld $t.o -L. -lxcselect -lSystem -o $t
    done
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 libxcselect.dylib $out/usr/lib/libxcselect.dylib
    install -Dm755 xcrun $out/usr/bin/xcrun
    install -Dm755 xcode-select $out/usr/bin/xcode-select
    # the default developer directory is the system's own toolchain: links to the tools in /usr/bin, so the
    # tool shims and xcrun find them without an install
    clt=$out/Library/Developer/CommandLineTools/usr/bin
    mkdir -p $clt
    # a developer directory holds Library and usr, MacPorts takes one without Library for no Xcode at all
    mkdir -p $out/Library/Developer/CommandLineTools/Library/Frameworks
    for t in python3 pip3 clang clang++ cc c++ ld ar nm ranlib strip as otool lipo install_name_tool dsymutil \
      lldb git make swift swiftc; do
      ln -s /usr/bin/$t $clt/$t
    done
    runHook postInstall
  '';

  dontFixup = true;
}
