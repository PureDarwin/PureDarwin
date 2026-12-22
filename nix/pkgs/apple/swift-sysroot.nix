# swift-sysroot.nix - the PD SDK with the PD dylibs, Foundation and CoreFoundation headers and the Swift clang
# modules (Darwin, Foundation, CoreFoundation, ObjectiveC, dispatch) that the Swift builds and apps compile against
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, swiftToolchain
, appleSdk
, libSystem
, libobjc
, libcxxDylib
, libcxxabiDylib
, corefoundation
, foundation
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Libraries/SwiftOverlays
, overlaySrc
  # propertize.py
, supplementalSrc
, python3
, objcApinotes
, dispatchModulemap
, cfModulemap
  # its Combine.framework, which the Dispatch module imports
, swiftRuntime
}:

let
  swiftRelease = import ./swift-release.nix;
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  sdk = "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-sysroot";
  inherit (swiftRelease) version;

  dontUnpack = true;
  nativeBuildInputs = [ python3 ];
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    # ld64 reads the SDK version from the path
    R=$TMPDIR/MacOSX14.5.sdk
    cp -rL ${sdk} $R
    chmod -R u+w $R
    cp -rL ${libSystem}/usr/lib/. ${libobjc}/usr/lib/. ${libcxxDylib}/usr/lib/. ${libcxxabiDylib}/usr/lib/. $R/usr/lib/
    cp -rL ${corefoundation}/usr/lib/. ${foundation}/usr/lib/. $R/usr/lib/
    chmod -R u+w $R
    rm -f $R/usr/lib/libSystem.tbd $R/usr/lib/libc++.tbd $R/usr/lib/libc++abi.tbd
    ln -sf libSystem.B.dylib $R/usr/lib/libSystem.dylib
    cp -rL ${foundation}/usr/include/Foundation $R/usr/include/
    F=$R/System/Library/Frameworks
    rm -rf $F/CoreFoundation.framework
    cp -rL ${corefoundation}/System/Library/Frameworks/CoreFoundation.framework $F/
    cp -a ${swiftRuntime}/System/Library/Frameworks/Combine.framework $F/
    chmod -R u+w $F
    mkdir -p $F/Foundation.framework/Modules $F/CoreFoundation.framework/Modules
    ln -sfn ../../../../usr/include/Foundation $F/Foundation.framework/Headers
    ln -sfn ../../../../usr/lib/libFoundation.dylib $F/Foundation.framework/Foundation
    chmod -R u+w $R
    cp ${cfModulemap} $F/CoreFoundation.framework/Modules/module.modulemap
    # CGPoint, CGSize and CGRect belong to the CoreFoundation module, a header only the other modules include is a copy in each of them
    sed -i 's|^#include <CoreFoundation/CFBase.h>$|&\n#include <CoreFoundation/CFCGTypes.h>|' $F/CoreFoundation.framework/Headers/CoreFoundation.h
    cp ${overlaySrc}/modules/Foundation.modulemap $F/Foundation.framework/Modules/module.modulemap
    cp ${overlaySrc}/modules/Foundation.apinotes $R/usr/include/Foundation/
    cp ${overlaySrc}/modules/ObjectiveC.modulemap $R/usr/include/objc/module.modulemap
    cp ${objcApinotes} $R/usr/include/objc/ObjectiveC.apinotes
    cp ${dispatchModulemap} $R/usr/include/dispatch/module.modulemap
    sed -i 's/^@interface NSDate : NSObject$/@interface NSDate : NSObject <NSCopying>/' $R/usr/include/Foundation/NSDate.h
    sed -i '/^@interface NSString : NSObject/a @property(readonly, copy) NSString *decomposedStringWithCanonicalMapping;\n@property(readonly, copy) NSString *precomposedStringWithCanonicalMapping;' $R/usr/include/Foundation/NSString.h
    echo '{"CanonicalName":"macosx14.5","Version":"14.5","MaximumDeploymentTarget":"26.5.99","DefaultDeploymentTarget":"14.5"}' > $R/SDKSettings.json
    sh ${overlaySrc}/gen-darwin-modulemap.sh $R ${swiftToolchain}/bin/clang ${arch}-apple-macosx13.0

    # the classes Swift's value types bridge to are NSCopying, as the dictionary key position and bridging need
    for c in NSString NSNumber NSDate NSURL NSValue NSError NSTimeZone NSCharacterSet NSArray NSDictionary NSSet; do
      sed -i -E "s/^(@interface $c(<[^>]*>)? : NSObject)( ?\{)?\$/\1 <NSCopying>\3/; s/^(@interface $c(<[^>]*>)? : NSObject) <NSFastEnumeration>/\1 <NSCopying, NSFastEnumeration>/" $R/usr/include/Foundation/*.h
    done

    # accessor method pairs as properties, so Swift imports them as such
    python3 ${supplementalSrc}/propertize.py $R/usr/include/Foundation

    # Foundation must not pull CoreGraphics in: CoreGraphics imports Foundation, which clang modules cannot cycle
    sed -i 's|^#if __has_include(<CoreGraphics/CGGeometry.h>)|#if 0|' $R/usr/include/Foundation/NSGeometry.h
    # the inline helpers there must read the same in every module that includes them
    sed -i -e 's/\bisnan(/__builtin_isnan(/g' -e 's/\bINFINITY\b/__builtin_inff()/g' $R/usr/include/Foundation/NSGeometry.h

    # dtrace.h's UUID typedef would shadow Foundation's UUID type
    sed -i 's/\bUUID\b/dtrace_uuid_t/g' $R/usr/include/sys/dtrace.h

    # os/lock.h (os_unfair_lock) as Darwin.os.lock, which Observation and Synchronization import
    echo '#include <os/lock.h>' | ${swiftToolchain}/bin/clang -x c -fsyntax-only -target ${arch}-apple-macosx13.0 -isysroot $R -
    head -n -1 $R/usr/include/module.modulemap > $TMPDIR/darwin.map
    printf '  module os { module lock { header "os/lock.h" export * } }\n}\nmodule MachO [system] [extern_c] { module dyld { header "mach-o/dyld.h" export * } }\n' >> $TMPDIR/darwin.map
    cp $TMPDIR/darwin.map $R/usr/include/module.modulemap

    # Foundation lives in its framework only: a second copy of the headers under usr/include/Foundation is claimed by
    # whichever module includes it first, and the Foundation apinotes (the bridging) then never apply
    rm -f $F/Foundation.framework/Headers
    mv $R/usr/include/Foundation $F/Foundation.framework/Headers

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out
    cp -a $R/. $out/
    runHook postInstall
  '';

  meta = {
    description = "PureDarwin SDK root with the Swift clang modules";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
