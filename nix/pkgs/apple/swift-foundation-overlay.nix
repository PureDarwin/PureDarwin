# swift-foundation-overlay.nix - the Swift Foundation module (libswiftFoundation): Objective-C Foundation's classes
# bridged to FoundationEssentials' value types, as /usr/lib/swift
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, patch
, swiftToolchain
, nativeLd
, swiftRuntime
, swiftSupplemental
, swiftFoundation
, swiftSysroot
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Libraries/SwiftOverlays, the build-overlay.sh script
, overlaySrc
  # src/Libraries/SwiftFoundation
, foundationSrc
}:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  platdef = lib.optionalString (arch == "arm64") "-DXNU_PLATFORM_MacOSX=1";

  swiftSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift";
    rev = "swift-6.3.3-RELEASE";
    hash = "sha256-7/jT/U0sOsr4iWnCluyUWjnD/XH5CnPyAG9EQ+Nq+tI=";
  };
  # the last release that still carried the open-source Darwin overlay
  swift54 = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift";
    rev = "swift-5.4.3-RELEASE";
    sparseCheckout = [ "stdlib/public/Darwin" "stdlib/public/SwiftShims" ];
    hash = "sha256-9hXo8I4QAGWJ4ZXIfBtTExQ9+IBmVxeKuyC6guDW9t0=";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-foundation-overlay";
  version = "6.3.3";

  dontUnpack = true;
  outputs = [ "out" "dev" ];
  nativeBuildInputs = [ patch ];
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    W=$TMPDIR/w
    mkdir -p $W/stage/usr/lib/swift
    STAGE=$W/stage/usr/lib/swift
    ln -s ${swiftSysroot} $W/MacOSX14.5.sdk
    for d in ${swiftRuntime.dev} ${swiftRuntime} ${swiftSupplemental.dev} ${swiftSupplemental} ${swiftFoundation.dev} ${swiftFoundation}; do
      cp -rT --no-preserve=mode $d/usr/lib/swift $STAGE
    done
    rm -rf $STAGE/Foundation.swiftmodule $STAGE/libswiftFoundation.dylib
    RES=$W/res
    mkdir -p $RES
    ln -s $STAGE $RES/macosx
    ln -s $STAGE/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s ${swiftSrc}/apinotes $RES/apinotes
    printf '%s\n' 'extern module SwiftShims "shims/module.modulemap"' 'extern module _SwiftConcurrencyShims "shims/module.modulemap"' 'extern module SwiftOverlayShims "shims/module.modulemap"' > $RES/module.modulemap

    # the overlay shims the kept 5.4.3 files import, and a Foundation one of our own
    O54=${swift54}/stdlib/public
    mkdir -p $W/ovshims
    cp $O54/SwiftShims/CoreFoundationOverlayShims.h $W/ovshims/
    cp ${foundationSrc}/PDFoundationShims.h ${foundationSrc}/CF/PDCalendarShims.h $W/ovshims/
    printf '%s\n' 'module _SwiftFoundationOverlayShims { header "PDFoundationShims.h" }' 'module _SwiftCoreFoundationOverlayShims { header "CoreFoundationOverlayShims.h" }' 'module _PDCalendarShims { header "PDCalendarShims.h" }' > $W/ovshims/module.modulemap

    # the 5.4.3 files that stand on PD's Foundation, patched, with ours beside them
    FO=$W/foundation
    mkdir -p $FO
    for f in Foundation ReferenceConvertible Boxing NSArray NSFastEnumeration String; do cp $O54/Darwin/Foundation/$f.swift $FO/; done
    # RunLoop and Date as schedulers, the notification, timer and data task publishers. PD has no NSOperationQueue
    # or Swift KVO yet, so their parts wait
    for f in Schedulers+Date Schedulers+RunLoop Publishers+Locking Publishers+NotificationCenter Publishers+Timer Publishers+URLSession; do
      cp $O54/Darwin/Foundation/$f.swift $FO/
    done
    chmod u+w $FO/*
    # PD keeps the NS spelling of the URL loading classes in Swift, the mangled names are the same
    sed -i -E -e "s/\\bURLSession(DataTask)?\\b/NSURLSession\\1/g; s/\\bURLResponse\\b/NSURLResponse/g; s/with: p\\.request,/with: p.request as NSURLRequest,/" $FO/Publishers+URLSession.swift
    (cd $FO && patch -p1 < ${foundationSrc}/swift-5.4.3-foundation.patch)
    cp ${foundationSrc}/*.swift ${foundationSrc}/*.m $FO/
    mkdir -p $W/core/include

    export ARCH=${arch} SWIFTC=${swiftToolchain}/bin/swiftc CLANG=${swiftToolchain}/bin/clang
    export SYSROOT=$W/MacOSX14.5.sdk RESDIR=$RES OUT=$STAGE LD=${nativeLd}/bin/ld WORK=$W
    export SWIFTSRC=${swiftSrc} OVSHIMS=$W/ovshims OBJCFLAGS="${platdef}"
    # Combine comes with the runtime, Foundation re-exports it
    cp -r ${swiftRuntime}/System/Library/Frameworks/Combine.framework $W/
    chmod -R u+w $W/Combine.framework
    CF=$W/Combine.framework/Versions/A
    COMBINE_ARGS="-F $W -Xlinker -dylib_file -Xlinker /System/Library/Frameworks/Combine.framework/Versions/A/Combine:$CF/Combine"

    # Locale and TimeZone on CoreFoundation, replacing the hooks FoundationEssentials leaves for ICU
    sh ${overlaySrc}/build-overlay.sh PDFoundationCF "$(ls ${foundationSrc}/CF/*.swift ${foundationSrc}/CF/*.m | tr '\n' ' ')" \
      -package-name SwiftFoundation $COMBINE_ARGS -Xfrontend -disable-availability-checking -I $STAGE/_FoundationCShims -framework Foundation -framework CoreFoundation
    # CGFloat, which Foundation bridges to NSNumber, lives in the CoreFoundation overlay, whose descriptor is hidden below macOS 14: dyld finds it by name
    FOUNDATION_ARGS="$COMBINE_ARGS -Xfrontend -disable-availability-checking -I $STAGE/_FoundationCShims -framework Foundation -framework CoreFoundation -Xlinker -U -Xlinker _\$s12CoreGraphics7CGFloatVMn"
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh Foundation "$(ls $FO/*.swift $FO/*.m | tr '\n' ' ')" $FOUNDATION_ARGS

    # apps built against macOS bind the members of the Essentials value types (URL, Data, Date and the like) as if Foundation declared the type,
    # ours are extensions from another module and carry the extension marker: a second link of the dylib adds the plain spelling of each as an alias,
    # so data (descriptors, conformances) and code both resolve to ours
    ${swiftToolchain}/bin/llvm-nm -gU $STAGE/libswiftFoundation.dylib | awk '{print $3}' | grep -E '^_\$s10Foundation([0-9]+[A-Za-z]+[VCO])+AAE' > $W/abi.syms || true
    sed -E 's/^(_\$s10Foundation([0-9]+[A-Za-z]+[VCO])+)AAE(.*)$/& \1\3/; s/ (.*)AcAE([0-9])/ \1AC\2/' $W/abi.syms > $W/abi.alias
    # types nested in an extension of a type whose name uses a word substitution, such as AttributeScopes.FoundationAttributes
    ${swiftToolchain}/bin/llvm-nm -gU $STAGE/libswiftFoundation.dylib | awk '{print $3}' | grep -E '^_\$s10Foundation[0-9]+[A-Za-z]+O0A[0-9]+[A-Za-z]+VAAE' | sed -E 's/^(.*V)AAE(.*)$/& \1\2/' >> $W/abi.alias || true
    # members of protocol extensions constrained to a type nested in an extension, such as FormatStyle where Self == Date.FormatStyle
    ${swiftToolchain}/bin/llvm-nm -gU $STAGE/libswiftFoundation.dylib | awk '{print $3}' | grep -E '^_\$s10Foundation[0-9]+[A-Za-z]+PA2A[0-9]+[A-Za-z]+VAAE' | sed -E 's/^(.*VA)AE(.*)$/& \1\2/; s/ (.*)VA([A-Z])/ \1V\2/' >> $W/abi.alias || true
    # the apps record libswiftFoundation as the home of those symbols and of the Essentials types themselves
    UNDERLYING=1 sh ${overlaySrc}/build-overlay.sh Foundation "$(ls $FO/*.swift $FO/*.m | tr '\n' ' ')" $FOUNDATION_ARGS \
      -Xlinker -alias_list -Xlinker $W/abi.alias -Xlinker -reexport_library -Xlinker $STAGE/libFoundationEssentials.dylib
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib/swift $dev/usr/lib/swift
    cp $W/stage/usr/lib/swift/libswiftFoundation.dylib $W/stage/usr/lib/swift/libswiftPDFoundationCF.dylib $out/usr/lib/swift/
    mkdir -p $out/System/Library/Frameworks
    cp -a $W/Combine.framework $out/System/Library/Frameworks/
    cp -a $W/stage/usr/lib/swift/Foundation.swiftmodule $W/stage/usr/lib/swift/PDFoundationCF.swiftmodule $dev/usr/lib/swift/
    runHook postInstall
  '';

  # the upstream sources it is built from, for their licence and NOTICE files
  passthru.licenceSrcs = [ swiftSrc ];
  meta = {
    description = "Swift Foundation module for PureDarwin (/usr/lib/swift)";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
