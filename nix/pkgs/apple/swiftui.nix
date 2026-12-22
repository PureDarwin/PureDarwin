# swiftui.nix - SwiftUI.framework: the SwiftUI Swift module and its dylib, installed as /System/Library/Frameworks/SwiftUI.framework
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
, mesa
, glu
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Frameworks/SwiftUI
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
  installName = "/System/Library/Frameworks/SwiftUI.framework/Versions/A/SwiftUI";
  fw = "${swiftFrameworks.dev}/System/Library/Frameworks";
in
stdenv.mkDerivation {
  pname = "puredarwin-swiftui";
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

    # text layout and drawing over CoreText and CoreGraphics, behind plain C types the Swift code can call
    ${swiftToolchain}/bin/clang -c -target ${arch}-apple-macosx14.0 -isysroot $W/MacOSX14.5.sdk -O2 -fPIC ${lib.optionalString (arch == "arm64") "-DXNU_PLATFORM_MacOSX=1"} \
      -F ${fw} -I ${src}/Shims -I ${mesa}/usr/include -Wno-everything ${src}/Shims/PDSwiftUIShims.m -o $W/shims.o

    COMMON="-target ${arch}-apple-macosx14.0 -sdk $W/MacOSX14.5.sdk -resource-dir $RES \
      -parse-as-library -enable-library-evolution -O -swift-version 5 -Xcc -U__OPTIMIZE__ ${platdef} \
      -Xfrontend -disable-objc-attr-requires-foundation-module -Xfrontend -disable-availability-checking -no-verify-emitted-module-interface \
      -module-cache-path $W/mcache -I $STAGE -I $STAGE/_FoundationCShims -I ${src}/Shims -F ${fw} -F ${swiftFoundationOverlay}/System/Library/Frameworks -Xcc -I${mesa}/usr/include -L $STAGE \
      -Xlinker -dylib_file -Xlinker /usr/lib/libGL.1.dylib:${mesa}/usr/lib/libGL.1.dylib -Xlinker -dylib_file -Xlinker /usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -ld-path=${nativeLd}/bin/ld"

    # the module sits inside the framework, found with -F
    FW=$W/SwiftUI.framework/Versions/A
    mkdir -p $FW/Modules/SwiftUI.swiftmodule $FW/Resources
    ${swiftToolchain}/bin/swiftc $COMMON -module-name SwiftUI \
      -Xlinker -dylib_file -Xlinker /System/Library/Frameworks/Combine.framework/Versions/A/Combine:${swiftFoundationOverlay}/System/Library/Frameworks/Combine.framework/Versions/A/Combine \
      -emit-module -emit-module-path $FW/Modules/SwiftUI.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-module-interface-path $FW/Modules/SwiftUI.swiftmodule/${arch}-apple-macos.swiftinterface \
      -emit-library -o $FW/SwiftUI \
      -Xlinker -install_name -Xlinker ${installName} \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      ${src}/*.swift $W/shims.o -framework Foundation -framework CoreText -framework AppKit
    cp ${src}/Info.plist $FW/Resources/Info.plist

    # TipKit, a Swift-only framework over SwiftUI and AppKit
    TK=$W/TipKit.framework/Versions/A
    ln -s Versions/A/Modules $W/SwiftUI.framework/Modules
    ln -s Versions/A/SwiftUI $W/SwiftUI.framework/SwiftUI
    mkdir -p $TK/Modules/TipKit.swiftmodule
    ${swiftToolchain}/bin/swiftc $COMMON -module-name TipKit -F $W \
      -emit-module -emit-module-path $TK/Modules/TipKit.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-library -o $TK/TipKit \
      -Xlinker -install_name -Xlinker /System/Library/Frameworks/TipKit.framework/Versions/A/TipKit \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      ${src}/TipKit/TipKit.swift -framework Foundation -framework AppKit -framework SwiftUI

    # _QuickLook_SwiftUI, SwiftUI view modifiers for Quick Look previews
    QL=$W/_QuickLook_SwiftUI.framework/Versions/A
    mkdir -p $QL/Modules/_QuickLook_SwiftUI.swiftmodule
    ${swiftToolchain}/bin/swiftc $COMMON -module-name _QuickLook_SwiftUI -F $W \
      -emit-module -emit-module-path $QL/Modules/_QuickLook_SwiftUI.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-library -o $QL/_QuickLook_SwiftUI \
      -Xlinker -install_name -Xlinker /System/Library/Frameworks/_QuickLook_SwiftUI.framework/Versions/A/_QuickLook_SwiftUI \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      ${src}/_QuickLook_SwiftUI/_QuickLook_SwiftUI.swift -framework Foundation -framework SwiftUI
    # PreviewsServicesUI, SwiftUI preview presentation suppression enum
    P=$W/PreviewsServicesUI.framework/Versions/A
    mkdir -p $P/Modules/PreviewsServicesUI.swiftmodule
    ${swiftToolchain}/bin/swiftc $COMMON -module-name PreviewsServicesUI -F $W \
      -emit-module -emit-module-path $P/Modules/PreviewsServicesUI.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-library -o $P/PreviewsServicesUI \
      -Xlinker -install_name -Xlinker /System/Library/PrivateFrameworks/PreviewsServicesUI.framework/Versions/A/PreviewsServicesUI \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      ${src}/PreviewsServicesUI/PreviewsServicesUI.swift
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    d=$out/System/Library/Frameworks/SwiftUI.framework
    mkdir -p $d
    cp -a $W/SwiftUI.framework/Versions $d/
    ln -s A $d/Versions/Current
    ln -s Versions/Current/SwiftUI $d/SwiftUI
    ln -s Versions/Current/Modules $d/Modules
    ln -s Versions/Current/Resources $d/Resources
    t=$out/System/Library/Frameworks/TipKit.framework
    mkdir -p $t
    cp -a $W/TipKit.framework/Versions $t/
    ln -s A $t/Versions/Current
    ln -s Versions/Current/TipKit $t/TipKit
    ln -s Versions/Current/Modules $t/Modules
    q=$out/System/Library/Frameworks/_QuickLook_SwiftUI.framework
    mkdir -p $q
    cp -a $W/_QuickLook_SwiftUI.framework/Versions $q/
    ln -s A $q/Versions/Current
    ln -s Versions/Current/_QuickLook_SwiftUI $q/_QuickLook_SwiftUI
    ln -s Versions/Current/Modules $q/Modules
    p=$out/System/Library/PrivateFrameworks/PreviewsServicesUI.framework
    mkdir -p $p
    cp -a $W/PreviewsServicesUI.framework/Versions $p/
    ln -s A $p/Versions/Current
    ln -s Versions/Current/PreviewsServicesUI $p/PreviewsServicesUI
    ln -s Versions/Current/Modules $p/Modules
    runHook postInstall
  '';

  meta = {
    description = "SwiftUI framework for PureDarwin";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
