# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
, ldid
}:

# crashreporterd, the corpse receiver writing .ips reports, and the pdsymbolicate and pdcrashes tools
stdenv.mkDerivation {
  pname = "puredarwin-crashreporterd";
  version = "0.1";

  src = lib.fileset.toSource {
    root = ../../../src/Userspace/Daemons/crashreporterd;
    fileset = ../../../src/Userspace/Daemons/crashreporterd;
  };

  nativeBuildInputs = [ ldid ];

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    CFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2 -g -Wall"
    LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5"
    for f in crashreporterd CRImages CRUnwind; do
      $CC $CFLAGS -c $f.c -o $f.o
    done
    $CC $LDFLAGS -o crashreporterd crashreporterd.o CRImages.o CRUnwind.o -lSystem
    ldid -Scrashreporterd.entitlements crashreporterd
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 crashreporterd $out/usr/libexec/crashreporterd
    install -Dm644 org.puredarwin.crashreporterd.plist \
      $out/System/Library/LaunchDaemons/org.puredarwin.crashreporterd.plist
    install -Dm755 pdsymbolicate.py $out/usr/bin/pdsymbolicate
    install -Dm755 pdcrashes.py $out/usr/bin/pdcrashes
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "The PureDarwin crash reporter, symbolicator and crash clustering";
    platforms = platforms.unix;
  };
}
