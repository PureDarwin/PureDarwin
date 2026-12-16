# libutil-dylib.nix - /usr/lib/libutil.dylib with humanize_number and its inverse, from the NetBSD sources the gpt tool carries
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, src
, targetTriple ? "x86_64-apple-darwin20.4"
}:

stdenv.mkDerivation {
  pname = "puredarwin-libutil-dylib";
  version = "1";
  inherit src;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -O2 -I. -I${libSystem}/usr/include -D_DARWIN_C_SOURCE -Wno-everything \
      -DHN_DECIMAL=1 -DHN_NOSPACE=2 -DHN_B=4 -DHN_DIVISOR_1000=8 -DHN_GETSCALE=0x10 -DHN_AUTOSCALE=0x20 -D_DIAGASSERT(x)=((void)0) -D__type_fit(t,v)=1"
    for f in humanize_number dehumanize_number; do
      $CC $CFLAGS -c $f.c -o $f.o
    done
    $CC -isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -dynamiclib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -install_name /usr/lib/libutil.dylib -compatibility_version 1.0.0 -current_version 1.0.0 \
      humanize_number.o dehumanize_number.o -lSystem -o libutil.dylib
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 libutil.dylib $out/usr/lib/libutil.dylib
    runHook postInstall
  '';

  dontFixup = true;

  # humanize_number and dehumanize_number from NetBSD, 2-clause BSD
  meta.license = [ lib.licenses.bsd2 ];
}
