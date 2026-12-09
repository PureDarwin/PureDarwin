# swift-tests.nix - Swift smoke test programs for PureDarwin, compiled against the Swift runtime and its modules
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
, swiftFrameworks
, cryptokit
, appintents
, mesa
, glu
, swiftSysroot
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Tests/Swift
, testSrc
}:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  platdef = lib.optionalString (arch == "arm64") "-Xcc -DXNU_PLATFORM_MacOSX=1";
  # one program per source file, named after it
  programs = [ "foundation-basic" "foundation-combine" "combine-behaviour" "foundation-objc" "foundation-locale" "appkit-app" "geometry-import" "string-bridge" "uttype-webkit" "cryptokit-sha256" "process-spawn" "foundation-kvo" "foundation-overlay" "foundation-localization" "foundation-formatstyle" "foundation-markdown" "appintents" ];
  swiftSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift";
    rev = "swift-6.3.3-RELEASE";
    hash = "sha256-7/jT/U0sOsr4iWnCluyUWjnD/XH5CnPyAG9EQ+Nq+tI=";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-tests";
  version = "6.3.3";

  dontUnpack = true;
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    W=$TMPDIR/w
    mkdir -p $W/stage/usr/lib/swift
    ln -s ${swiftSysroot} $W/MacOSX14.5.sdk
    for d in ${swiftRuntime.dev} ${swiftRuntime} ${swiftSupplemental.dev} ${swiftSupplemental} ${swiftFoundation.dev} ${swiftFoundation} ${swiftFoundationOverlay.dev} ${swiftFoundationOverlay} ${swiftFrameworks.dev} ${swiftFrameworks}; do
      cp -rT --no-preserve=mode $d/usr/lib/swift $W/stage
    done
    RES=$W/res
    mkdir -p $RES
    ln -s $W/stage $RES/macosx
    ln -s $W/stage/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s ${swiftSrc}/apinotes $RES/apinotes
    printf '%s\n' 'extern module SwiftShims "shims/module.modulemap"' 'extern module _SwiftConcurrencyShims "shims/module.modulemap"' 'extern module SwiftOverlayShims "shims/module.modulemap"' > $RES/module.modulemap
    mkdir -p $W/out
    for p in ${lib.concatStringsSep " " programs}; do
      ${swiftToolchain}/bin/swiftc -target ${arch}-apple-macosx26.5 -sdk $W/MacOSX14.5.sdk -resource-dir $RES \
        -ld-path=${nativeLd}/bin/ld -Xcc -U__OPTIMIZE__ ${platdef} -swift-version 5 \
        -I $W/stage -I $W/stage/_FoundationCShims -F ${swiftFrameworks.dev}/System/Library/Frameworks -F ${cryptokit}/System/Library/Frameworks -F ${appintents}/System/Library/Frameworks -I ${appintents.dev}/include/AppIntents -F ${swiftFoundationOverlay}/System/Library/Frameworks -Xlinker -dylib_file -Xlinker /System/Library/Frameworks/Combine.framework/Versions/A/Combine:${swiftFoundationOverlay}/System/Library/Frameworks/Combine.framework/Versions/A/Combine -Xcc -I${mesa}/usr/include -Xlinker -dylib_file -Xlinker /usr/lib/libGL.1.dylib:${mesa}/usr/lib/libGL.1.dylib -Xlinker -dylib_file -Xlinker /usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -L $W/stage ${testSrc}/$p.swift -o $W/out/$p
    done
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/local/bin
    cp $W/out/* $out/usr/local/bin/
    runHook postInstall
  '';

  meta = {
    description = "Swift smoke tests for PureDarwin";
    license = lib.licenses.mpl20;
    platforms = lib.platforms.unix;
  };
}
