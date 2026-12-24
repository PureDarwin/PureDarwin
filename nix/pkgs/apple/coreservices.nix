# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, libSystem
, corefoundation
, foundation
, src
, appleSdk
}:

# CoreServices umbrella: the CarbonCore Multiprocessing entry points, a
# LaunchServices built on a directory scan of the application folders, and
# the FSEvents stream API over /dev/fsevents or kqueue.
# See src/Libraries/CoreServices.

let
in
stdenv.mkDerivation {
  pname = "puredarwin-coreservices";
  version = "0.1";

  inherit src;

  buildPhase = ''
    runHook preBuild

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    # CFNetwork's code is linked into CoreServices, as apps built against the SDK bind CFNetwork's symbols
    # (kCFNetworkProxies*, kCFStreamSSL*, CFHost) to the CoreServices umbrella. CFNetwork.framework below
    # re-exports CoreServices for apps that bind them to CFNetwork, so neither side needs a new dependency.
    mkdir -p cfn-include/CFNetwork
    cp src/Frameworks/CFNetwork/*.h cfn-include/CFNetwork/
    for f in CFProxySupport CFHTTPMessage CFHost; do
      ${darwinCrossToolchain}/bin/${targetTriple}-clang \
        -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 -O2 -D_DARWIN_C_SOURCE \
        -Icfn-include -I${corefoundation}/include \
        -c src/Frameworks/CFNetwork/$f.c -o $f.o
    done

    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -I${corefoundation}/include \
      -Isrc/Libraries/CoreServices/include \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices \
      -compatibility_version 1 -current_version 1 \
      -Wl,-fixup_chains \
      -Wl,-reexported_symbols_list,src/Libraries/CoreServices/CoreServices.reexports \
      src/Libraries/CoreServices/MultiprocessingCompat.c \
      src/Libraries/CoreServices/LaunchServices.c \
      src/Libraries/CoreServices/OpenItems.c \
      src/Libraries/CoreServices/FSEvents.c \
      src/Libraries/CoreServices/FileManager.c \
      src/Libraries/CoreServices/UTType.c \
      src/Libraries/CoreServices/SharedFileList.c \
      src/Libraries/CoreServices/UnicodeUtilities.c \
      src/Libraries/CoreServices/AEDescriptors.c \
      src/Libraries/CoreServices/CarbonCoreExtras.c \
      src/Libraries/CoreServices/ComponentManager.c \
      src/Libraries/CoreServices/TextEncodings.c \
      src/Libraries/CoreServices/LaunchServicesPrivate.c \
      -L${foundation}/usr/lib -lFoundation \
      CFProxySupport.o CFHTTPMessage.o CFHost.o \
      -Wl,-reexport-lCoreFoundation -lSystem \
      -o CoreServices

    # CFNetwork.framework: CoreServices (where its code lives) and Foundation's URL loading classes re-exported
    echo "// re-exports only" > cfn-empty.c
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -mmacosx-version-min=26.5 -c cfn-empty.c -o cfn-empty.o
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,/System/Library/Frameworks/CFNetwork.framework/Versions/A/CFNetwork \
      -compatibility_version 1 -current_version 1 \
      -Wl,-fixup_chains \
      cfn-empty.o \
      -Wl,-reexport_library,CoreServices \
      -Wl,-reexport_library,${foundation}/usr/lib/libFoundation.dylib \
      -lSystem \
      -o CFNetwork

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    fwdir=$out/System/Library/Frameworks/CoreServices.framework
    mkdir -p "$fwdir/Versions/A/Resources"
    cp CoreServices "$fwdir/Versions/A/CoreServices"
    mkdir -p "$fwdir/Versions/A/Headers"
    cp src/Libraries/CoreServices/include/CoreServices/*.h "$fwdir/Versions/A/Headers/"
    mkdir -p "$out/usr/include/CoreServices"
    cp src/Libraries/CoreServices/include/CoreServices/*.h "$out/usr/include/CoreServices/"
    ln -sf A "$fwdir/Versions/Current"
    ln -sf Versions/Current/CoreServices "$fwdir/CoreServices"
    ln -sf Versions/Current/Resources "$fwdir/Resources"
    ln -sf Versions/Current/Headers "$fwdir/Headers"

    cfn=$out/System/Library/Frameworks/CFNetwork.framework
    install -Dm755 CFNetwork "$cfn/Versions/A/CFNetwork"
    mkdir -p "$cfn/Versions/A/Headers" "$cfn/Versions/A/Resources" "$out/usr/include/CFNetwork"
    cp cfn-include/CFNetwork/*.h "$cfn/Versions/A/Headers/"
    cp cfn-include/CFNetwork/*.h "$out/usr/include/CFNetwork/"
    cat > "$cfn/Versions/A/Resources/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>CFNetwork</string>
	<key>CFBundleIdentifier</key>
	<string>com.apple.CFNetwork</string>
	<key>CFBundlePackageType</key>
	<string>FMWK</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0</string>
</dict>
</plist>
PLIST
    ln -sf A "$cfn/Versions/Current"
    ln -sf Versions/Current/CFNetwork "$cfn/CFNetwork"
    ln -sf Versions/Current/Resources "$cfn/Resources"
    ln -sf Versions/Current/Headers "$cfn/Headers"
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "CoreServices umbrella framework (CarbonCore Multiprocessing entry points)";
    platforms = platforms.unix;
  };
}
