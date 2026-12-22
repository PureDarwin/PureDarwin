# appintents.nix - AppIntents.framework: the AppIntents Swift module and its dylib, installed as /System/Library/Frameworks/AppIntents.framework
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, swiftToolchain
, nativeLd
, swiftRuntime
, swiftSupplemental
, swiftFoundation
, swiftFoundationOverlay
, swiftSysroot
  # CoreSpotlight.framework, whose attribute set class indexed entities hand back, from the AppKit-free half
, appFrameworks
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Frameworks/AppIntents
, src
}:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  platdef = lib.optionalString (arch == "arm64") "-Xcc -DXNU_PLATFORM_MacOSX=1";
  swiftSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift";
    rev = "swift-6.4.4-RELEASE";
    hash = "sha256-lfgmY0h9E0gZnEprciLF2O+Nr6HUPFrWUpLiBbQtrMw=";
  };
  installName = "/System/Library/Frameworks/AppIntents.framework/Versions/A/AppIntents";
  coreSpotlight = "/System/Library/Frameworks/CoreSpotlight.framework/Versions/A/CoreSpotlight";
in
stdenv.mkDerivation {
  pname = "puredarwin-appintents";
  version = "0.1";

  dontUnpack = true;
  dontFixup = true;
  # dev holds the clang module the Swift module imports, for Swift code built against it: -I $dev/include/AppIntents
  outputs = [ "out" "dev" ];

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

    # the module sits inside the framework, found with -F
    FW=$W/AppIntents.framework/Versions/A
    mkdir -p $FW/Modules/AppIntents.swiftmodule $FW/Resources
    ${swiftToolchain}/bin/swiftc -target ${arch}-apple-macosx14.0 -sdk $W/MacOSX14.5.sdk -resource-dir $RES \
      -parse-as-library -enable-library-evolution -O -swift-version 5 -Xcc -U__OPTIMIZE__ ${platdef} \
      -Xfrontend -disable-availability-checking -no-verify-emitted-module-interface \
      -module-cache-path $W/mcache -I $STAGE -I $STAGE/_FoundationCShims -I ${src}/Shims -F ${swiftFoundationOverlay}/System/Library/Frameworks -L $STAGE \
      -Xlinker -dylib_file -Xlinker /System/Library/Frameworks/Combine.framework/Versions/A/Combine:${swiftFoundationOverlay}/System/Library/Frameworks/Combine.framework/Versions/A/Combine \
      -ld-path=${nativeLd}/bin/ld -module-name AppIntents \
      -emit-module -emit-module-path $FW/Modules/AppIntents.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-module-interface-path $FW/Modules/AppIntents.swiftmodule/${arch}-apple-macos.swiftinterface \
      -emit-library -o $FW/AppIntents \
      -Xlinker -install_name -Xlinker ${installName} \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      ${src}/*.swift -framework Foundation ${appFrameworks.core or appFrameworks}${coreSpotlight}
    cp ${src}/Info.plist $FW/Resources/Info.plist
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    d=$out/System/Library/Frameworks/AppIntents.framework
    mkdir -p $d
    cp -a $W/AppIntents.framework/Versions $d/
    ln -s A $d/Versions/Current
    ln -s Versions/Current/AppIntents $d/AppIntents
    ln -s Versions/Current/Modules $d/Modules
    ln -s Versions/Current/Resources $d/Resources
    mkdir -p $dev/include
    cp -r ${src}/Shims $dev/include/AppIntents
    runHook postInstall
  '';

  meta = {
    description = "AppIntents framework for PureDarwin";
    license = lib.licenses.mpl20;
    platforms = lib.platforms.unix;
  };
}
