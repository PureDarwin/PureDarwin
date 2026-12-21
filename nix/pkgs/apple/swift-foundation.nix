# swift-foundation.nix - swift-foundation (FoundationEssentials and the collections it uses) of Swift 6.4.4,
# built on the swift runtime and Synchronization as /usr/lib/swift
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
, swiftSupplemental
, cmake
, ninja
, targetTriple ? "x86_64-apple-darwin20.4"
, probe ? true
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
  sfSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift-foundation";
    rev = "swift-6.4.4-RELEASE";
    hash = "sha256-hQyqjUmxNR9jQQj5lvhpLpCxJ3jLou1JzR4xHDObcA0=";
  };
  icuSrc = fetchFromGitHub {
    owner = "swiftlang";
    repo = "swift-foundation-icu";
    rev = "swift-6.4.4-RELEASE";
    hash = "sha256-+Syca40t4KYTs6Y0qgfntziUebEmHdq1tNNbLau4bwc=";
  };
  collectionsSrc = fetchFromGitHub {
    owner = "apple";
    repo = "swift-collections";
    rev = "1.1.6";
    hash = "sha256-+f9Azcl+NbDvxlMsX0UbT3n87aYaBR1Kjp3rDqoLgkA=";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-foundation";
  version = "6.4.4";

  dontUnpack = true;
  outputs = [ "out" "dev" ];
  nativeBuildInputs = [ python3 cmake ninja ];
  dontUseCmakeConfigure = true;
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
    cp -r --no-preserve=mode ${swiftSupplemental.dev}/usr/lib/swift/. $STAGE/usr/lib/swift/
    cp -r --no-preserve=mode ${swiftSupplemental}/usr/lib/swift/. $STAGE/usr/lib/swift/
    chmod -R u+w $STAGE
    RES=$W/res
    mkdir -p $RES
    ln -s $STAGE/usr/lib/swift $RES/macosx
    ln -s $STAGE/usr/lib/swift/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s $S/apinotes $RES/apinotes
    cp $S/stdlib/public/SwiftShims/swift/shims/parent.modulemap $RES/module.modulemap

    cat > $W/pd-darwin.cmake <<EOF
    set(CMAKE_SYSTEM_NAME Darwin)
    set(CMAKE_C_COMPILER_WORKS YES)
    set(CMAKE_CXX_COMPILER_WORKS YES)
    set(CMAKE_Swift_COMPILER_WORKS YES)
    set(CMAKE_C_COMPILER ${swiftToolchain}/bin/clang)
    set(CMAKE_CXX_COMPILER ${swiftToolchain}/bin/clang++)
    set(CMAKE_Swift_COMPILER ${swiftToolchain}/bin/swiftc)
    set(CMAKE_Swift_NUM_THREADS $NIX_BUILD_CORES CACHE STRING "")
    set(CMAKE_AR ${swiftToolchain}/bin/llvm-ar CACHE FILEPATH "")
    set(CMAKE_RANLIB ${swiftToolchain}/bin/llvm-ranlib CACHE FILEPATH "")
    set(CMAKE_INSTALL_NAME_TOOL ${darwinCrossToolchain}/bin/${targetTriple}-install_name_tool CACHE FILEPATH "")
    set(CMAKE_OSX_SYSROOT $R CACHE PATH "")
    set(CMAKE_FIND_ROOT_PATH $R)
    set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
    set(CMAKE_C_FLAGS_INIT "-fuse-ld=${nativeLd}/bin/ld ${platdef}")
    set(CMAKE_CXX_FLAGS_INIT "-fuse-ld=${nativeLd}/bin/ld ${platdef}")
    set(CMAKE_Swift_FLAGS_INIT "-sdk $R -resource-dir $RES -ld-path=${nativeLd}/bin/ld -Xcc -U__OPTIMIZE__ -Xfrontend -disable-availability-checking -enable-experimental-feature ImportMacroAliases ${lib.optionalString (platdef != "") "-Xcc ${platdef}"}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "-L$STAGE/usr/lib/swift")
    EOF

    cp -r --no-preserve=mode ${sfSrc} $W/sfsrc
    cp -r --no-preserve=mode ${icuSrc} $W/icusrc
    cp -r --no-preserve=mode ${collectionsSrc} $W/colsrc
    # the os module is a single Swift module here, no os.log submodule
    find $W/sfsrc/Sources -name '*.swift' -print0 | xargs -0 sed -i -e 's/import os\.log/import os/g'
    # no removefile or copyfile here, the portable paths in FileOperations stand in
    # Foundation's Objective-C NSNotificationCenter is the NotificationCenter of Swift code here, so the Essentials one is renamed out of the way
    find $W/sfsrc/Sources/FoundationEssentials -name '*.swift' -print0 | xargs -0 sed -i -e 's/\bNotificationCenter\b/_EssentialsNotificationCenter/g'
    sed -i '300,590 s/canImport(Darwin)/false/' $W/sfsrc/Sources/FoundationEssentials/FileManager/FileOperations.swift
    sed -i 's/CLOCK_REALTIME/_CLOCK_REALTIME/' $W/sfsrc/Sources/FoundationEssentials/Date.swift
    # PD's libc has no quotactl, no quotas then
    sed -i 's/quotactl(path, QCMD(cmd, type), Int32(bitPattern: uid), buffer.baseAddress!) == 0/(false \&\& buffer.count > 0 \&\& QCMD(cmd, type) > 0 \&\& uid > 0 \&\& path.pointee > 0)/' $W/sfsrc/Sources/FoundationEssentials/FileManager/FileManager+Files.swift
    # no thermal pressure notification on PD
    sed -i 's/return kOSThermalNotificationPressureLevelName;/return "";/' $W/sfsrc/Sources/_FoundationCShims/platform_shims.c
    # CocoaError names its domain to Error as it does on macOS, where it is a stored NSError, not its type name
    cat >> $W/sfsrc/Sources/FoundationEssentials/Error/CocoaError.swift <<'CE'
    extension CocoaError {
        public var _domain: String { Self.errorDomain }
    }
    CE
    # the list item delimiter key lives here so its witness table is public, as apps that use it link it
    cat >> $W/sfsrc/Sources/FoundationEssentials/AttributedString/FoundationAttributes.swift <<'LD'
    extension AttributeScopes.FoundationAttributes {
        @frozen
        public enum ListItemDelimiterAttribute: CodableAttributedStringKey {
            public typealias Value = Character
            public static let name = "NSListItemDelimiter"

            public static func encode(_ value: Character, to encoder: any Encoder) throws {
                var c = encoder.singleValueContainer()
                try c.encode(String(value))
            }

            public static func decode(from decoder: any Decoder) throws -> Character {
                let s = try decoder.singleValueContainer().decode(String.self)
                guard s.count == 1 else { throw CocoaError(CocoaError.Code(rawValue: 4866)) }
                return s[s.startIndex]
            }
        }
    }
    LD
    # Include the legacy Data representation selected by the Darwin deployment target.
    echo 'target_sources(FoundationEssentials PRIVATE Representations/Data+LegacyRepresentation.swift)' >> $W/sfsrc/Sources/FoundationEssentials/Data/CMakeLists.txt
    # the public value types mangle as Foundation, the module Apple-built apps bind them to (they moved to FoundationEssentials on macOS 14 and kept their names)
    echo 'target_compile_options(FoundationEssentials PRIVATE "SHELL:-Xfrontend -module-abi-name -Xfrontend Foundation")' >> $W/sfsrc/Sources/FoundationEssentials/CMakeLists.txt
    # Use the portable allocation path when typed allocation APIs are unavailable.
    echo 'target_compile_options(FoundationEssentials PRIVATE -DNO_TYPED_MALLOC)' >> $W/sfsrc/Sources/FoundationEssentials/CMakeLists.txt
    # and resilient, as Apple's is: the classes and protocols of apps built for macOS are called through dispatch thunks
    echo 'target_compile_options(FoundationEssentials PRIVATE -enable-library-evolution)' >> $W/sfsrc/Sources/FoundationEssentials/CMakeLists.txt
    # libtool for the static archives swiftc makes
    mkdir -p $W/bin
    cat > $W/bin/libtool <<'LT'
    #!/bin/sh
    out=
    ins=
    while [ $# -gt 0 ]; do
      case $1 in
        -static) ;;
        -o) shift; out=$1 ;;
        -filelist) shift; ins="$ins $(cat $1)" ;;
        -*) ;;
        *) ins="$ins $1" ;;
      esac
      shift
    done
    rm -f "$out"
    exec LLVMAR --format=darwin crs "$out" $ins
    LT
    sed -i "s|LLVMAR|${swiftToolchain}/bin/llvm-ar|" $W/bin/libtool
    chmod +x $W/bin/libtool
    export PATH=$W/bin:$PATH
    cmake -S $W/sfsrc -B $W/sf -G Ninja \
      --toolchain $W/pd-darwin.cmake \
      -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
      -DCMAKE_C_COMPILER_TARGET=${arch}-apple-macosx13.0 \
      -DCMAKE_CXX_COMPILER_TARGET=${arch}-apple-macosx13.0 \
      -DCMAKE_Swift_COMPILER_TARGET=${arch}-apple-macosx13.0 \
      -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON \
      -DCMAKE_INSTALL_PREFIX=/usr \
      -DCMAKE_INSTALL_NAME_DIR=/usr/lib/swift -DCMAKE_BUILD_WITH_INSTALL_NAME_DIR=ON \
      -D_SwiftFoundationICU_SourceDIR=$W/icusrc \
      -D_SwiftCollections_SourceDIR=$W/colsrc \
      -DSwiftFoundation_MACRO=${swiftToolchain}/lib/swift/host/plugins
    ninja -C $W/sf -k 0 FoundationEssentials > $W/ninja.log 2>&1 || ${if probe then "true" else "exit 1"}
    mkdir -p $out
    cp $W/ninja.log $out/ninja.log
    tail -c 6000 $W/ninja.log

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib/swift $dev/usr/lib/swift
    cp -a $W/sf/lib/*.dylib $out/usr/lib/swift/
    cp -a $W/sf/swift/. $dev/usr/lib/swift/
    cp -a $W/sf/_CModulesForClients/_FoundationCShims $dev/usr/lib/swift/
    runHook postInstall
  '';

  # the upstream sources it is built from, for their licence and NOTICE files
  passthru.licenceSrcs = [ swiftSrc sfSrc icuSrc collectionsSrc ];
  meta = {
    description = "swift-foundation for PureDarwin (/usr/lib/swift)";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
