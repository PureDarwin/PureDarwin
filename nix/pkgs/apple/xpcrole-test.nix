# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, security, corefoundation, python3
, src ? ../../../src/Tests/xpcrole
, targetTriple ? "x86_64-apple-darwin20.4" }:

# RoleTest.app: a client and a bundled XPC service that asks for _RoleAccount root (launchd/pd_role_root.c) and
# acts only on an administrator's authorization (pdauthd), plus roleattack for the attack tests. The image or
# the test installs RoleTest.app root-owned under /Applications.
stdenv.mkDerivation {
  pname = "puredarwin-xpcrole-test";
  version = "0.2";
  inherit src;
  nativeBuildInputs = [ python3 ];
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    for name in roleclient roleservice roleattack; do
      $cc -isysroot "$SDK" -mmacosx-version-min=26.5 -fblocks -Wall -O1 -I${libSystem}/usr/include \
        -F${security}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks \
        -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
        -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
        -Wl,-platform_version,macos,26.5,26.5 \
        $name.c -framework Security -lSystem -o $name
    done
    # launchd reads only binary Info.plists for root services, as Xcode ships them
    python3 -c 'import plistlib,sys; plistlib.dump(plistlib.load(open(sys.argv[1],"rb")), open(sys.argv[2],"wb"), fmt=plistlib.FMT_BINARY)' \
      Info.plist Info.bplist
    runHook postBuild
  '';

  installPhase = ''
    app=$out/Applications/RoleTest.app/Contents
    svc=$app/XPCServices/org.puredarwin.roletest.xpc/Contents
    install -Dm755 roleclient $app/MacOS/roleclient
    install -Dm755 roleservice $svc/MacOS/org.puredarwin.roletest
    install -Dm644 Info.bplist $svc/Info.plist
    install -Dm755 roleattack $out/usr/local/bin/roleattack
    install -Dm755 vmtest.sh $out/usr/local/share/xpcrole/vmtest.sh
  '';

  meta.platforms = lib.platforms.unix;
}
