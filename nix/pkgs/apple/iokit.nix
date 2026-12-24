# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, libSystem
, corefoundation
, iokitCFStatic
, libobjc
, foundation
, isArmv6 ? lib.hasPrefix "armv6-" targetTriple
, appleSdk
, xnuIokitSrc ? ../../../src/Kernel/xnu/iokit/IOKit
}:

let
in
stdenv.mkDerivation {
  pname = "puredarwin-iokit";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    # -Wl,-fixup_chains: same eager-bind fix as corefoundation.nix - PD's
    # dyld lazy-binding path is fragile and this dylib's own internal calls
    # need to not go through it.
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -L${libobjc}/usr/lib -L${foundation}/usr/lib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,/usr/lib/libIOKitCF.dylib \
      -compatibility_version 1 -current_version 1 \
      -Wl,-force_load,${iokitCFStatic}/usr/lib/system/libIOKitCF.a \
      ${lib.optionalString (!isArmv6) "-Wl,-fixup_chains"} \
      -lobjc -lFoundation -lCoreFoundation -lSystem \
      -o libIOKitCF.dylib

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib
    cp libIOKitCF.dylib $out/usr/lib/

    fwdir=$out/System/Library/Frameworks/IOKit.framework
    mkdir -p "$fwdir/Versions/A/Resources"
    ln -s ../../../../../../usr/lib/libIOKitCF.dylib "$fwdir/Versions/A/IOKit"
    ln -sf A "$fwdir/Versions/Current"
    ln -sf Versions/Current/IOKit "$fwdir/IOKit"
    ln -sf Versions/Current/Resources "$fwdir/Resources"
    # IOKitLib and the IOKitUser headers, so clients find <IOKit/...> through -F as on macOS
    mkdir -p "$fwdir/Versions/A/Headers"
    # the xnu headers the framework carries, xnu's INSTALL_IF_MI_LIST
    for h in IOBSD.h IOKitKeys.h IOKitServer.h IOReturn.h IOSharedLock.h IOTypes.h IOMapTypes.h \
             OSMessageNotification.h IODataQueueShared.h IOMessage.h IORPC.h IOUserServer.h; do
      cp ${xnuIokitSrc}/$h "$fwdir/Versions/A/Headers/"
    done
    cp -r ${iokitCFStatic}/include/IOKit/. "$fwdir/Versions/A/Headers/"
    ln -sf Versions/Current/Headers "$fwdir/Headers"
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    license = licenses.apsl20;
    description = "Real CF-shaped IOKitLib (IOServiceGetMatchingService, IORegistryEntryCreateCFProperty, etc), linked against real CoreFoundation";
    platforms = platforms.unix;
  };
}
