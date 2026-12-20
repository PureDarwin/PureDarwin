# charts.nix - Charts.framework: the Swift Charts module and its dylib over SwiftUI, installed as /System/Library/Frameworks/Charts.framework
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
, swiftSysroot
, swiftui
, mesa
, glu
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Frameworks/Charts
, src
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
  installName = "/System/Library/Frameworks/Charts.framework/Versions/A/Charts";
  fw = "${swiftFrameworks.dev}/System/Library/Frameworks";
in
stdenv.mkDerivation {
  pname = "puredarwin-charts";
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
    for d in ${swiftRuntime.dev} ${swiftRuntime} ${swiftSupplemental.dev} ${swiftSupplemental} ${swiftFoundation.dev} ${swiftFoundation} ${swiftFoundationOverlay.dev} ${swiftFoundationOverlay} ${swiftFrameworks.dev} ${swiftFrameworks}; do
      cp -rT --no-preserve=mode $d/usr/lib/swift $STAGE
    done
    RES=$W/res
    mkdir -p $RES
    ln -s $STAGE $RES/macosx
    ln -s $STAGE/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s ${swiftSrc}/apinotes $RES/apinotes
    printf '%s\n' 'extern module SwiftShims "shims/module.modulemap"' 'extern module _SwiftConcurrencyShims "shims/module.modulemap"' 'extern module SwiftOverlayShims "shims/module.modulemap"' > $RES/module.modulemap

    # the module sits inside the framework, found with -F, SwiftUI's comes from its own package
    CH=$W/Charts.framework/Versions/A
    mkdir -p $CH/Modules/Charts.swiftmodule
    ${swiftToolchain}/bin/swiftc -target ${arch}-apple-macosx14.0 -sdk $W/MacOSX14.5.sdk -resource-dir $RES \
      -parse-as-library -enable-library-evolution -O -swift-version 5 -Xcc -U__OPTIMIZE__ ${platdef} \
      -Xfrontend -disable-availability-checking -no-verify-emitted-module-interface \
      -module-cache-path $W/mcache -I $STAGE -I $STAGE/_FoundationCShims -F ${fw} -F ${swiftFoundationOverlay}/System/Library/Frameworks \
      -F ${swiftui}/System/Library/Frameworks -Xcc -I${mesa}/usr/include -L $STAGE -ld-path=${nativeLd}/bin/ld \
      -Xlinker -dylib_file -Xlinker /System/Library/Frameworks/Combine.framework/Versions/A/Combine:${swiftFoundationOverlay}/System/Library/Frameworks/Combine.framework/Versions/A/Combine \
      -Xlinker -dylib_file -Xlinker /usr/lib/libGL.1.dylib:${mesa}/usr/lib/libGL.1.dylib -Xlinker -dylib_file -Xlinker /usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib \
      -module-name Charts \
      -emit-module -emit-module-path $CH/Modules/Charts.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-module-interface-path $CH/Modules/Charts.swiftmodule/${arch}-apple-macos.swiftinterface \
      -emit-library -o $CH/Charts \
      -Xlinker -install_name -Xlinker ${installName} \
      -Xlinker -compatibility_version -Xlinker 1.0.0 -Xlinker -current_version -Xlinker 8.0.82 \
      ${src}/*.swift -framework Foundation -framework SwiftUI
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    c=$out/System/Library/Frameworks/Charts.framework
    mkdir -p $c
    cp -a $W/Charts.framework/Versions $c/
    ln -s A $c/Versions/Current
    ln -s Versions/Current/Charts $c/Charts
    ln -s Versions/Current/Modules $c/Modules
    runHook postInstall
  '';

  meta = {
    description = "Charts framework for PureDarwin";
    license = with lib.licenses; [ mpl20 bsd2 ];
    platforms = lib.platforms.unix;
  };
}
