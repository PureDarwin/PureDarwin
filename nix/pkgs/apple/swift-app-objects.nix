# swift-app-objects.nix - the Swift halves of Network and StoreKit and all of WidgetKit as objects, which app-frameworks links into each framework
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, swiftToolchain
, swiftRuntime
, swiftSupplemental
, swiftFoundation
, swiftFoundationOverlay
, swiftSysroot
, targetTriple ? "x86_64-apple-darwin20.4"
  # the framework source directories by name, e.g. Network = ./src/Frameworks/Network
, srcs
}:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  platdef = lib.optionalString (arch == "arm64") "-Xcc -DXNU_PLATFORM_MacOSX=1";
  swiftSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift";
    rev = "swift-6.3.3-RELEASE";
    hash = "sha256-7/jT/U0sOsr4iWnCluyUWjnD/XH5CnPyAG9EQ+Nq+tI=";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-app-objects";
  version = "0.1";

  dontUnpack = true;
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    W=$TMPDIR/w
    STAGE=$W/stage
    mkdir -p $STAGE
    ln -s ${swiftSysroot} $W/MacOSX14.5.sdk
    for d in ${swiftRuntime.dev} ${swiftRuntime} ${swiftSupplemental.dev} ${swiftSupplemental} ${swiftFoundation.dev} ${swiftFoundation} ${swiftFoundationOverlay.dev} ${swiftFoundationOverlay}; do
      cp -rT --no-preserve=mode $d/usr/lib/swift $STAGE
    done
    RES=$W/res
    mkdir -p $RES
    ln -s $STAGE $RES/macosx
    ln -s $STAGE/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s ${swiftSrc}/apinotes $RES/apinotes
    printf '%s\n' 'extern module SwiftShims "shims/module.modulemap"' 'extern module _SwiftConcurrencyShims "shims/module.modulemap"' 'extern module SwiftOverlayShims "shims/module.modulemap"' > $RES/module.modulemap
    mkdir -p $W/out
    for m in Network StoreKit WidgetKit; do
      case $m in Network) s=${srcs.Network} ;; StoreKit) s=${srcs.StoreKit} ;; WidgetKit) s=${srcs.WidgetKit} ;; esac
      ${swiftToolchain}/bin/swiftc -target ${arch}-apple-macosx14.0 -sdk $W/MacOSX14.5.sdk -resource-dir $RES \
        -parse-as-library -enable-library-evolution -O -swift-version 5 -Xcc -U__OPTIMIZE__ ${platdef} \
        -Xfrontend -disable-availability-checking -no-verify-emitted-module-interface \
        -module-cache-path $W/mcache -I $STAGE -I $STAGE/_FoundationCShims -F ${swiftFoundationOverlay}/System/Library/Frameworks \
        -module-name $m -c -wmo $s/$m.swift -o $W/out/$m.o
    done
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/lib
    cp $W/out/*.o $out/lib/
    runHook postInstall
  '';

  meta = {
    description = "Swift parts of PureDarwin's Network, StoreKit and WidgetKit frameworks";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
