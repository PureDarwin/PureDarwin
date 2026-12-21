# appinstall.nix - hdiutil, diskimagesd, installer, pkgutil, xip, open and the apps that open disk images, packages and archives
{ stdenv, lib, fetchFromGitHub, darwinCrossToolchain, nativeLd, appleSdk, libSystem
, corefoundation, foundation, libobjc, appkit, onyx2d, coretext, quartzcore
, coregraphics, applicationservices, coreservices, windowserver, iokit, diskArbitration, openglFramework, mesa
, zlib, bzip2, xz, security, python3

, src ? ../../../src/Userspace/Argon/AppInstall
, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  # Apple's LZFSE reference coder, BSD-3-Clause, for ULFO disk images
  lzfseSrc = fetchFromGitHub {
    owner = "lzfse";
    repo = "lzfse";
    rev = "lzfse-1.0";
    sha256 = "1mfh6y6vpvxsdwmqmfbkqkwvxc0pz2dqqc72c6fk9sbsrxxaghd5";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-appinstall";
  version = "0.1";
  inherit src;
  nativeBuildInputs = [ python3 ];
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    cflags="-isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -fno-stack-protector -O2 -Wall
      -Wno-deprecated-declarations -I. -I${lzfseSrc}/src -I${zlib}/include -I${bzip2}/include -I${xz}/include
      -I${libSystem}/usr/include -I${corefoundation}/include -I${coreservices}/usr/include"
    ldflags="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib
      -F${security}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks
      -F${coreservices}/System/Library/Frameworks -F${iokit}/System/Library/Frameworks
      -F${diskArbitration}/System/Library/Frameworks
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib
      -Wl,-platform_version,macos,26.5,26.5"
    complibs="${zlib}/lib/libz.a ${bzip2}/lib/libbz2.a ${xz}/lib/liblzma.a"

    mkdir -p objs
    for f in ${lzfseSrc}/src/lzfse_*.c ${lzfseSrc}/src/lzvn_*.c; do
      [ "$(basename $f)" = lzfse_main.c ] && continue
      $cc $cflags -Wno-unused-variable -c "$f" -o objs/$(basename "$f" .c).o
    done
    for f in udif decode xar; do $cc $cflags -c $f.c -o objs/$f.o; done

    $cc $cflags -F${diskArbitration}/System/Library/Frameworks $ldflags hdiutil.c \
      -framework DiskArbitration -lCoreFoundation -lSystem -o hdiutil
    $cc $cflags $ldflags mkbom.c -lSystem -o mkbom
    $cc $cflags $ldflags ditto.c -lSystem -o ditto
    $cc $cflags $ldflags diskutil.c -lSystem -o diskutil
    $cc $cflags -F${diskArbitration}/System/Library/Frameworks $ldflags diskimagesd.c objs/udif.o \
      objs/lzfse_*.o objs/lzvn_*.o $complibs -framework DiskArbitration -framework IOKit -lCoreFoundation -lSystem -o diskimagesd
    $cc $cflags $ldflags installer.c objs/decode.o objs/xar.o $complibs -lSystem -o installer
    $cc $cflags $ldflags xip.c pdai.c sha.c xipsig.c ${zlib}/lib/libz.a ${xz}/lib/liblzma.a -framework Security -lSystem -o xip
    $cc $cflags $ldflags pkgutil.c -lCoreFoundation -lSystem -o pkgutil
    $cc $cflags $ldflags open.c -framework CoreServices -lCoreFoundation -lSystem -o open
    $cc $cflags $ldflags DiskImageMounter.c -framework CoreServices -lCoreFoundation -lSystem -o DiskImageMounter
    $cc $cflags $ldflags ArchiveUtility.c pdai.c -framework Security -lSystem -o ArchiveUtility
    # the install helper: a relay for the programs above and Finder, and the service launchd runs as root for it
    $cc $cflags $ldflags appinstall-service.c sha.c -framework Security -lSystem -o appinstall-service
    $cc $cflags $ldflags pdappinstall.c -lSystem -o pdappinstall
    # launchd reads only binary Info.plists for root services, as Xcode ships them
    python3 -c 'import plistlib,sys; plistlib.dump(plistlib.load(open(sys.argv[1],"rb")), open(sys.argv[2],"wb"), fmt=plistlib.FMT_BINARY)' \
      pdappinstall-service-Info.plist service-Info.bplist

    $cc $cflags -x objective-c -fno-objc-arc -fblocks \
      -I${libobjc}/usr/include -I${foundation}/usr/include -I${onyx2d}/usr/include -I${coretext}/usr/include \
      -I${quartzcore}/usr/include -I${applicationservices}/usr/include -I${coregraphics}/usr/include \
      -I${windowserver}/usr/include -I${mesa}/usr/include -F${appkit}/System/Library/Frameworks -F${openglFramework}/System/Library/Frameworks \
      -c PackageInstaller.m -o objs/PackageInstaller.o
    for f in pdai sha; do $cc $cflags -F${security}/System/Library/Frameworks -c $f.c -o objs/$f.o; done
    $cc $ldflags -L${libobjc}/usr/lib -L${foundation}/usr/lib -L${appkit}/usr/lib -L${onyx2d}/usr/lib \
      -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${coregraphics}/usr/lib -L${windowserver}/usr/lib \
      objs/PackageInstaller.o objs/pdai.o objs/sha.o -framework Security \
      -lAppKit -lQuartzCore -lCoreText -lCoreGraphics -lOnyx2D -lWindowServer \
      -lFoundation -lCoreFoundation -lobjc -lSystem -o Installer
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 hdiutil $out/usr/bin/hdiutil
    install -Dm755 mkbom $out/usr/bin/mkbom
    install -Dm755 ditto $out/usr/bin/ditto
    install -Dm755 diskutil $out/usr/sbin/diskutil
    install -Dm755 diskimagesd $out/usr/libexec/diskimagesd
    install -Dm644 org.puredarwin.diskimagesd.plist $out/System/Library/LaunchDaemons/org.puredarwin.diskimagesd.plist
    install -Dm755 open $out/usr/bin/open
    install -Dm755 xip $out/usr/bin/xip
    install -Dm755 pkgutil $out/usr/sbin/pkgutil
    install -Dm755 installer $out/usr/sbin/installer
    cs=$out/System/Library/CoreServices
    install -Dm755 Installer "$cs/Installer.app/Contents/MacOS/Installer"
    install -Dm644 Installer-Info.plist "$cs/Installer.app/Contents/Info.plist"
    install -Dm755 DiskImageMounter "$cs/DiskImageMounter.app/Contents/MacOS/DiskImageMounter"
    install -Dm644 DiskImageMounter-Info.plist "$cs/DiskImageMounter.app/Contents/Info.plist"
    install -Dm755 ArchiveUtility "$cs/Applications/Archive Utility.app/Contents/MacOS/Archive Utility"
    install -Dm644 ArchiveUtility-Info.plist "$cs/Applications/Archive Utility.app/Contents/Info.plist"
    # under /Applications (launchd starts root services only from there), hidden by its dot: the relay Finder, xip
    # and Archive Utility start, and the service it reaches. Only root may own any of it (image.nix)
    helper="$out/Applications/.PDAppInstall.app/Contents"
    install -Dm755 pdappinstall "$helper/MacOS/pdappinstall"
    install -Dm644 pdappinstall-Info.plist "$helper/Info.plist"
    install -Dm755 appinstall-service "$helper/XPCServices/org.puredarwin.appinstall.xpc/Contents/MacOS/org.puredarwin.appinstall"
    install -Dm644 service-Info.bplist "$helper/XPCServices/org.puredarwin.appinstall.xpc/Contents/Info.plist"
    runHook postInstall
  '';

  meta = with lib; {
    description = "Disk images, installer packages and archives: hdiutil, installer, pkgutil, xip, open and their apps";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
