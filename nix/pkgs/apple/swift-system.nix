# swift-system.nix - the Swift System module (FilePath, FileDescriptor, Errno) from apple/swift-system, as /usr/lib/swift/libswiftSystem.dylib
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, swiftToolchain
, nativeLd
, swiftRuntime
, swiftSupplemental
, swiftSysroot
, targetTriple ? "x86_64-apple-darwin20.4"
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
  # Apache-2.0. Built without SYSTEM_PACKAGE, so the module is System, the name the OS library has
  src = fetchFromGitHub {
    owner = "apple";
    repo = "swift-system";
    rev = "1.4.2";
    hash = "sha256-Ju9GpfRugKCNCxpuJdNcXdRz2ywkSMjgtkS9CbgyQw8=";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-swift-system";
  version = "1.4.2";

  dontUnpack = true;
  dontFixup = true;
  outputs = [ "out" "dev" ];

  buildPhase = ''
    runHook preBuild
    export HOME=$TMPDIR
    W=$TMPDIR/w
    STAGE=$W/stage
    mkdir -p $STAGE $W/out/System.swiftmodule
    ln -s ${swiftSysroot} $W/MacOSX14.5.sdk
    for d in ${swiftRuntime.dev} ${swiftRuntime} ${swiftSupplemental.dev} ${swiftSupplemental}; do
      cp -rT --no-preserve=mode $d/usr/lib/swift $STAGE
    done
    RES=$W/res
    mkdir -p $RES
    ln -s $STAGE $RES/macosx
    ln -s $STAGE/shims $RES/shims
    ln -s ${swiftToolchain}/lib/swift/clang $RES/clang
    ln -s ${swiftSrc}/apinotes $RES/apinotes
    printf '%s\n' 'extern module SwiftShims "shims/module.modulemap"' 'extern module _SwiftConcurrencyShims "shims/module.modulemap"' 'extern module SwiftOverlayShims "shims/module.modulemap"' > $RES/module.modulemap
    # MachPort.swift is left out: it needs the Darwin.Mach submodule PD does not have, plutil uses FilePath only
    ${swiftToolchain}/bin/swiftc -target ${arch}-apple-macosx14.0 -sdk $W/MacOSX14.5.sdk -resource-dir $RES \
      -parse-as-library -enable-library-evolution -O -swift-version 5 -Xcc -U__OPTIMIZE__ ${platdef} \
      -Xfrontend -disable-availability-checking -no-verify-emitted-module-interface \
      -module-cache-path $W/mcache -I $STAGE -I ${src}/Sources/CSystem/include -L $STAGE \
      -ld-path=${nativeLd}/bin/ld -module-name System -D SYSTEM_PACKAGE_DARWIN \
      -emit-module -emit-module-path $W/out/System.swiftmodule/${arch}-apple-macos.swiftmodule \
      -emit-module-interface-path $W/out/System.swiftmodule/${arch}-apple-macos.swiftinterface \
      -emit-library -o $W/out/libswiftSystem.dylib \
      -Xlinker -install_name -Xlinker /usr/lib/swift/libswiftSystem.dylib \
      -Xlinker -compatibility_version -Xlinker 1.0.0 \
      $(find ${src}/Sources/System -name '*.swift' ! -name MachPort.swift | sort)
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 $W/out/libswiftSystem.dylib $out/usr/lib/swift/libswiftSystem.dylib
    mkdir -p $dev/usr/lib/swift
    cp -r $W/out/System.swiftmodule $dev/usr/lib/swift/
    runHook postInstall
  '';

  # the upstream sources it is built from, for their licence and NOTICE files
  passthru.licenceSrcs = [ src swiftSrc ];
  meta = {
    description = "Swift System module for PureDarwin (/usr/lib/swift/libswiftSystem.dylib)";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
  };
}
