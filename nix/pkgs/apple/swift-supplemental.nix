# swift-supplemental.nix - Observation, Synchronization, os and the string processing modules (_RegexParser,
# _StringProcessing, RegexBuilder) of Swift 6.4.4, built on the swift runtime as /usr/lib/swift
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, python3
, swiftToolchain
, darwinCrossToolchain
, nativeLd
, swiftRuntime
, swiftSysroot
, targetTriple ? "x86_64-apple-darwin20.4"
  # src/Libraries/SwiftOverlays
, overlaySrc
  # src/Libraries/SwiftSupplemental
, supplementalSrc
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
  # _StringProcessing and RegexBuilder live in their own repository, pinned by the same tag
  stringProcessing = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift-experimental-string-processing";
    rev = "swift-6.4.4-RELEASE";
    hash = "sha256-cze1PkEMYui51/HzULfbsQwPinsj8wkQOQGKJ5yOOb8=";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-supplemental";
  version = "6.4.4";

  dontUnpack = true;
  outputs = [ "out" "dev" ];
  nativeBuildInputs = [ python3 ];
  dontFixup = true;

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    W=$TMPDIR/w
    R=$W/MacOSX14.5.sdk
    mkdir -p $W

    # the same sysroot the runtime was built against
    ln -s ${swiftSysroot} $R

    S=$W/swift
    cp -r ${swiftSrc} $S
    chmod -R u+w $S

    # the stage is the runtime's modules and dylibs, the new modules land beside them
    STAGE=$W/stage
    mkdir -p $STAGE/usr/lib/swift
    cp -a ${swiftRuntime.dev}/usr/lib/swift/. $STAGE/usr/lib/swift/
    chmod -R u+w $STAGE
    cp -a ${swiftRuntime}/usr/lib/swift/. $STAGE/usr/lib/swift/
    chmod -R u+w $STAGE
    RES=$W/res
    mkdir -p $RES
    ln -s $STAGE/usr/lib/swift $RES/macosx
    ln -s $STAGE/usr/lib/swift/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s $S/apinotes $RES/apinotes
    cp $S/stdlib/public/SwiftShims/swift/shims/parent.modulemap $RES/module.modulemap

    # SwiftStdlib x.y macros as the library builds define them, the deployment target ones pinned to the target
    : > $W/avail.rsp
    grep -v '^[[:space:]]*\(#.*\)\?$' $S/utils/availability-macros.def | while IFS= read -r d; do
      echo "-Xfrontend -define-availability -Xfrontend \"$d\"" >> $W/avail.rsp
      case $d in
        SwiftStdlib*) echo "-Xfrontend -define-availability -Xfrontend \"StdlibDeploymentTarget''${d#SwiftStdlib}\"" | sed 's/:.*/:macOS 13.0"/' >> $W/avail.rsp ;;
      esac
    done

    export ARCH=${arch} SWIFTC=${swiftToolchain}/bin/swiftc CLANG=${swiftToolchain}/bin/clang
    export SYSROOT=$R RESDIR=$RES OUT=$STAGE/usr/lib/swift LD=${nativeLd}/bin/ld WORK=$W
    export SWIFTSRC=$S OVSHIMS=$W/ovshims OBJCFLAGS="${platdef}"
    mkdir -p $W/ovshims $W/core/include
    B="sh ${overlaySrc}/build-overlay.sh"
    COMMON="-Xfrontend -disable-implicit-string-processing-module-import -Xfrontend -disable-availability-checking @$W/avail.rsp"
    EXP="-enable-experimental-feature NoncopyableGenerics2 -enable-experimental-feature SuppressedAssociatedTypes -enable-experimental-feature SE427NoInferenceOnExtension -enable-experimental-feature NonescapableTypes -enable-experimental-feature LifetimeDependence -enable-experimental-feature InoutLifetimeDependence -enable-experimental-feature LifetimeDependenceMutableAccessors -enable-upcoming-feature MemberImportVisibility"

    # Observation, the @Observable macro is the host toolchain's ObservationMacros plugin
    O=$S/stdlib/public/Observation/Sources/Observation
    $B Observation "$O/ContinuousObservation.swift $O/Locking.swift $O/Observable.swift $O/ObservationRegistrar.swift $O/ObservationTracking.swift $O/Observations.swift $O/ThreadLocal.swift ${overlaySrc}/Observation/PDObservationTLS.c" \
      $COMMON $EXP -enable-experimental-feature Macros -enable-experimental-feature ExtensionMacros

    # the os module: Logger, OSLog and OSAllocatedUnfairLock for swift-foundation and apps
    $B os "${supplementalSrc}/os/os.swift" $COMMON

    # Synchronization
    Y=$S/stdlib/public/Synchronization
    $B Synchronization "$Y/Atomics/Atomic.swift $Y/Atomics/AtomicBool.swift $Y/Atomics/AtomicFloats.swift $Y/Atomics/AtomicLazyReference.swift $Y/Atomics/AtomicMemoryOrderings.swift $Y/Atomics/AtomicOptional.swift $Y/Atomics/AtomicPointers.swift $Y/Atomics/AtomicRepresentable.swift $Y/Atomics/WordPair.swift $Y/Atomics/AtomicStorage.swift.gyb $Y/Atomics/AtomicIntegers.swift.gyb $Y/Cell.swift $Y/Mutex/Mutex.swift $Y/Mutex/DarwinImpl.swift" \
      $COMMON $EXP -enable-builtin-module -strict-memory-safety \
      -enable-experimental-feature RawLayout -enable-experimental-feature StaticExclusiveOnly -enable-experimental-feature Extern \
      -runtime-compatibility-version none

    # string processing
    P=${stringProcessing}/Sources
    SPF="-Xfrontend -disable-implicit-concurrency-module-import -Xfrontend -disable-implicit-string-processing-module-import -Xfrontend -disable-availability-checking @$W/avail.rsp"
    RP=$(cd $P/_RegexParser && find . -name '*.swift' | sed "s|^\./|$P/_RegexParser/|" | sort | tr '\n' ' ')
    $B _RegexParser "$RP" $SPF
    SP=$(cd $P/_StringProcessing && find . -name '*.swift' | sed "s|^\./|$P/_StringProcessing/|" | sort | tr '\n' ' ')
    $B _StringProcessing "$SP $P/_CUnicode/UnicodeData.c $P/_CUnicode/UnicodeScalarProps.c" $SPF -DRESILIENT_LIBRARIES -l swift_RegexParser
    RB=$(cd $P/RegexBuilder && find . -name '*.swift' | sed "s|^\./|$P/RegexBuilder/|" | sort | tr '\n' ' ')
    $B RegexBuilder "$RB" $SPF -l swift_RegexParser -l swift_StringProcessing

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib/swift $dev/usr/lib/swift
    for m in Observation os Synchronization _RegexParser _StringProcessing RegexBuilder; do
      cp -a $W/stage/usr/lib/swift/libswift$m.dylib $out/usr/lib/swift/
      cp -a $W/stage/usr/lib/swift/$m.swiftmodule $dev/usr/lib/swift/
    done
    runHook postInstall
  '';

  # the upstream sources it is built from, for their licence and NOTICE files
  passthru.licenceSrcs = [ swiftSrc stringProcessing ];
  meta = {
    description = "Swift 6.4.4 Observation, Synchronization and string processing for PureDarwin (/usr/lib/swift)";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
