# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, corefoundation, libobjc
, src
, cryptoHeaders ? ../../../src/Libraries/CommonCrypto/include
, targetTriple ? "x86_64-apple-darwin20.4" }:

# dsuser that keeps local accounts in dslocal (passwd runs it), dscl and dseditgroup over the same records, and
# pdaccountsd that changes them for people. They need no desktop, loginwindow installs them with itself
stdenv.mkDerivation {
  pname = "puredarwin-account-tools";
  version = "0.1";
  inherit src;
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    link="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libobjc}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5"
    for f in pdaccounts pdaccounts_client dsuser dscl dseditgroup pdaccountsd; do
      $cc -isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2 -Wall \
        -I. -I${cryptoHeaders} -I${libSystem}/usr/include -I${libobjc}/usr/include -I${corefoundation}/include \
        -c $f.c -o $f.o
    done
    $cc $link dsuser.o pdaccounts.o pdaccounts_client.o -lCoreFoundation -lobjc -lSystem -o dsuser
    $cc $link dscl.o pdaccounts.o -lCoreFoundation -lobjc -lSystem -o dscl
    $cc $link dseditgroup.o pdaccounts.o -lCoreFoundation -lobjc -lSystem -o dseditgroup
    $cc $link pdaccountsd.o pdaccounts.o pdaccounts_client.o -lCoreFoundation -lobjc -lSystem -o pdaccountsd
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 dsuser "$out/usr/sbin/dsuser"
    # package scripts make their service users and groups with these, by these paths
    install -Dm755 dscl "$out/usr/bin/dscl"
    install -Dm755 dseditgroup "$out/usr/sbin/dseditgroup"
    install -Dm755 pdaccountsd "$out/usr/libexec/pdaccountsd"
    install -Dm644 org.puredarwin.pdaccountsd.plist "$out/System/Library/LaunchDaemons/org.puredarwin.pdaccountsd.plist"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin account tools: dsuser, dscl, dseditgroup and pdaccountsd over the dslocal records";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
