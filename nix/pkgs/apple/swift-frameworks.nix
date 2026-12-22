# swift-frameworks.nix - AppKit, CoreGraphics, CoreText, QuartzCore and what they import as frameworks Swift can import:
# their headers with the accessor methods declared as properties, a clang module map each, the dylib to link, and the
# AppKit and CoreGraphics Swift modules. Use -F $dev/System/Library/Frameworks -Xcc -I$dev/usr/include
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, python3
, swiftToolchain
, nativeLd
, swiftRuntime
, swiftSupplemental
, swiftFoundation
, swiftFoundationOverlay
, swiftSysroot
, appkit
, coregraphics
, coredata
, coretext
, quartzcore
, applicationservices
, corevideo
, openglFramework
, mesa
, glu
, onyx2d
, windowserver
, freetype2
, fontconfig
, libSystem
, libobjc
, corefoundation
, foundation
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Libraries/SwiftOverlays, the build-overlay.sh script
, overlaySrc
  # src/Libraries/SwiftSupplemental, propertize.py
, supplementalSrc
  # src/Libraries/SwiftFrameworks
, frameworksSrc
  # UniformTypeIdentifiers and WebKit, the Objective-C frameworks the Swift modules over them link
, appFrameworks
}:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  platdef = lib.optionalString (arch == "arm64") "-DXNU_PLATFORM_MacOSX=1";
  swiftSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift";
    rev = "swift-6.4.4-RELEASE";
    hash = "sha256-lfgmY0h9E0gZnEprciLF2O+Nr6HUPFrWUpLiBbQtrMw=";
  };
  frameworks = {
    CoreGraphics = coregraphics;
    CoreData = coredata;
    CoreText = coretext;
    QuartzCore = quartzcore;
    ApplicationServices = applicationservices;
    CoreVideo = corevideo;
    OpenGL = openglFramework;
    AppKit = appkit;
    UniformTypeIdentifiers = appFrameworks;
    WebKit = appFrameworks;
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-frameworks";
  version = "0.1";

  dontUnpack = true;
  outputs = [ "out" "dev" ];
  dontFixup = true;
  nativeBuildInputs = [ python3 ];

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    W=$TMPDIR/w
    F=$W/F
    mkdir -p $F
    ${lib.concatStrings (lib.mapAttrsToList (name: pkg: ''
      d=$F/${name}.framework
      mkdir -p $d/Headers $d/Modules
      cp -rL --no-preserve=mode ${pkg}/System/Library/Frameworks/${name}.framework/Versions/A/Headers/. $d/Headers/
      # a framework from an SDK stub (appkit-sdk) has a tbd in place of its binary
      if [ -e ${pkg}/System/Library/Frameworks/${name}.framework/Versions/A/${name}.tbd ]; then
        ln -s ${pkg}/System/Library/Frameworks/${name}.framework/Versions/A/${name}.tbd $d/${name}.tbd
      else
        ln -s ${pkg}/System/Library/Frameworks/${name}.framework/Versions/A/${name} $d/${name}
      fi
      printf '%s\n' 'framework module ${name} {' '  umbrella header "${name}.h"' '  export *' '  module * { export * }' '}' > $d/Modules/module.modulemap
    '') frameworks)}
    python3 ${supplementalSrc}/propertize.py $F

    # the Swift side builds on the stage the other Swift derivations make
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
    mkdir -p $W/ovshims $W/core/include

    export ARCH=${arch} SWIFTC=${swiftToolchain}/bin/swiftc CLANG=${swiftToolchain}/bin/clang
    export SYSROOT=$W/MacOSX14.5.sdk RESDIR=$RES OUT=$STAGE LD=${nativeLd}/bin/ld WORK=$W
    export SWIFTSRC=${swiftSrc} OVSHIMS=$W/ovshims OBJCFLAGS="${platdef}"
    # the dylibs the frameworks depend on, found by their install names under this second root when linking
    L=$W/linkroot
    mkdir -p $L
    for p in ${appkit} ${coregraphics} ${coredata} ${coretext} ${quartzcore} ${applicationservices} ${corevideo} ${openglFramework} ${onyx2d} ${windowserver} ${mesa} ${glu}; do
      cp -rsn $p/. $L/ 2>/dev/null || true
    done
    chmod -R u+w $L
    mkdir -p $L/usr/lib
    for p in ${freetype2} ${fontconfig}; do
      for f in $p/lib/*.dylib; do ln -sfn $f $L/usr/lib/$(basename $f); done
    done
    # dependents of AppKit that live outside the SDK, as the framework itself is linked
    DYLIBFILES=""
    for pair in /usr/lib/libGL.1.dylib:${mesa}/usr/lib/libGL.1.dylib /usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib; do
      DYLIBFILES="$DYLIBFILES -Xlinker -dylib_file -Xlinker $pair"
    done
    COMMON="$DYLIBFILES -F ${swiftFoundationOverlay}/System/Library/Frameworks -Xlinker -dylib_file -Xlinker /System/Library/Frameworks/Combine.framework/Versions/A/Combine:${swiftFoundationOverlay}/System/Library/Frameworks/Combine.framework/Versions/A/Combine -no-verify-emitted-module-interface -Xfrontend -disable-availability-checking -F $F -Xcc -I${mesa}/usr/include -I $STAGE/_FoundationCShims"
    # DeveloperToolsSupport, a Swift-only framework the AppKit module and SwiftUI build on.
    # Its library is linked from the stage by its module link name and loaded from the framework
    mkdir -p $STAGE/DeveloperToolsSupport.swiftmodule
    $SWIFTC -target ${arch}-apple-macosx13.0 -sdk $SYSROOT -resource-dir $RES \
      -module-name DeveloperToolsSupport -module-link-name swiftDeveloperToolsSupport \
      -parse-as-library -enable-library-evolution -O -Xcc -U__OPTIMIZE__ -swift-version 5 \
      -Xfrontend -disable-objc-attr-requires-foundation-module -I $STAGE -module-cache-path $W/mcache-dts \
      -emit-module -emit-module-path $STAGE/DeveloperToolsSupport.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-module-interface-path $STAGE/DeveloperToolsSupport.swiftmodule/${arch}-apple-macos.swiftinterface \
      -emit-library -o $STAGE/libswiftDeveloperToolsSupport.dylib -L $STAGE -ld-path=$LD \
      -Xlinker -install_name -Xlinker /System/Library/Frameworks/DeveloperToolsSupport.framework/Versions/A/DeveloperToolsSupport \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      $COMMON ${frameworksSrc}/DeveloperToolsSupport/DeveloperToolsSupport.swift
    # ModelCatalog, the private catalog of on-device model assets, empty here
    $SWIFTC -target ${arch}-apple-macosx13.0 -sdk $SYSROOT -resource-dir $RES \
      -module-name ModelCatalog -parse-as-library -enable-library-evolution -O -Xcc -U__OPTIMIZE__ -swift-version 5 \
      -Xfrontend -disable-objc-attr-requires-foundation-module -I $STAGE -module-cache-path $W/mcache-mc \
      -emit-library -o $STAGE/ModelCatalog -L $STAGE -ld-path=$LD \
      -Xlinker -install_name -Xlinker /System/Library/PrivateFrameworks/ModelCatalog.framework/Versions/A/ModelCatalog \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      $COMMON ${frameworksSrc}/ModelCatalog/ModelCatalog.swift
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh CoreGraphics "${frameworksSrc}/CoreGraphics.swift" $COMMON -framework CoreGraphics
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh CoreData "${frameworksSrc}/CoreData.swift" $COMMON -framework CoreData
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh QuartzCore ${frameworksSrc}/QuartzCore.swift $COMMON -framework QuartzCore
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh AppKit "${frameworksSrc}/AppKit.swift ${frameworksSrc}/AppKitNotifications.swift" $COMMON -framework AppKit
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh UniformTypeIdentifiers ${frameworksSrc}/UniformTypeIdentifiers/UniformTypeIdentifiers.swift $COMMON -framework UniformTypeIdentifiers
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh WebKit ${frameworksSrc}/WebKit/WebKit.swift $COMMON -framework WebKit -framework AppKit
    sh ${overlaySrc}/build-overlay.sh Cocoa ${frameworksSrc}/Cocoa/Cocoa.swift $COMMON -framework AppKit
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib/swift $dev/System/Library/Frameworks $dev/usr/lib/swift
    cp $W/stage/libswiftAppKit.dylib $W/stage/libswiftQuartzCore.dylib $W/stage/libswiftCoreGraphics.dylib $W/stage/libswiftCoreData.dylib $W/stage/libswiftUniformTypeIdentifiers.dylib $W/stage/libswiftWebKit.dylib $W/stage/libswiftCocoa.dylib $out/usr/lib/swift/
    cp -a $W/F/. $dev/System/Library/Frameworks/
    d=$out/System/Library/Frameworks/DeveloperToolsSupport.framework
    mkdir -p $d/Versions/A
    cp $W/stage/libswiftDeveloperToolsSupport.dylib $d/Versions/A/DeveloperToolsSupport
    ln -s A $d/Versions/Current
    ln -s Versions/Current/DeveloperToolsSupport $d/DeveloperToolsSupport
    cp $W/stage/libswiftDeveloperToolsSupport.dylib $dev/usr/lib/swift/
    m=$out/System/Library/PrivateFrameworks/ModelCatalog.framework
    mkdir -p $m/Versions/A
    cp $W/stage/ModelCatalog $m/Versions/A/ModelCatalog
    ln -s A $m/Versions/Current
    ln -s Versions/Current/ModelCatalog $m/ModelCatalog
    ln -s ${mesa}/usr/include $dev/usr/include
    cp -a $W/stage/AppKit.swiftmodule $W/stage/QuartzCore.swiftmodule $W/stage/CoreGraphics.swiftmodule $W/stage/CoreData.swiftmodule $W/stage/UniformTypeIdentifiers.swiftmodule $W/stage/WebKit.swiftmodule $W/stage/Cocoa.swiftmodule $W/stage/DeveloperToolsSupport.swiftmodule $dev/usr/lib/swift/
    runHook postInstall
  '';

  # the upstream sources it is built from, for their licence and NOTICE files
  passthru.licenceSrcs = [ swiftSrc ];
  meta = {
    description = "PureDarwin frameworks as Swift clang modules, with the AppKit and CoreGraphics Swift modules";
    license = lib.licenses.mpl20;
    platforms = lib.platforms.unix;
  };
}
