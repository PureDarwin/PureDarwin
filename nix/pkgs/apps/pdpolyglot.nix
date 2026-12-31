# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# PDPolyglot: x86_64 Darwin programs on arm64 PureDarwin, translated by FEXCore.
# The kernel hands an x86_64 Mach-O to /usr/libexec/pdpolyglot/runtime when booted
# unless booted with pdpolyglot=0. The runtime maps it with the x86_64 dyld and libSystem kept
# under /usr/libexec/pdpolyglot/x86_64 and runs them in FEXCore.
{ stdenv
, lib
, cmake
, ninja
, python3
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, targetTriple ? "arm64-apple-darwin20.4"
, appleSdk
  # FEX source, the pin fex-wow64 builds from
, fexSrc
  # the x86_64 libSystem: its dyld and dylibs are the guest's root
, x86LibSystem
  # x86_64 dylibs outside libSystem that it links: libobjc (libxpc), libc++, libc++abi
, x86Libraries ? [ ]
  # x86_64 programs to try the translator with, copied to usr/libexec/pdpolyglot/tests
, x86TestPrograms ? [ ]
  # x86_64 toolchain, when given the test programs in tests/ are built with it, x86_64 in
  # tests/ and arm64 in tests/arm64 to compare with
, x86Toolchain ? null
, nativeLdForX86 ? nativeLd
  # x86_64 frameworks for the guest root: their System/Library/Frameworks and usr/lib dylibs
, x86Frameworks ? [ ]
  # Foundation, CoreFoundation and libobjc of each architecture, for the Foundation test tool
, x86Foundation ? null
, x86CoreFoundation ? null
, x86Objc ? null
, arm64Foundation ? null
, arm64CoreFoundation ? null
, arm64Objc ? null
}:

let
  targetInfo = import ../../lib/target-info.nix targetTriple;
in
stdenv.mkDerivation {
  pname = "puredarwin-pdpolyglot";
  version = "0.1";

  src = fexSrc;
  pdpolyglotSrc = ../../../src/Userspace/Compat/pdpolyglot;

  nativeBuildInputs = [ cmake ninja python3 ];

  postPatch = ''
    bash $pdpolyglotSrc/patch-fex.sh
  '';

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    compat=$pdpolyglotSrc/fex-compat
    common="-I$compat -include $compat/pd_fex_compat.h -isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include"
    export PD_CFLAGS="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include"
    export PD_CXXFLAGS="$PD_CFLAGS -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1"
    export PD_LDFLAGS="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lc++ -lSystem"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export CXX="${darwinCrossToolchain}/bin/${targetTriple}-clang++"

    cat > puredarwin-toolchain.cmake <<EOF
set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_PROCESSOR ${targetInfo.mesonCpu})
set(CMAKE_OSX_SYSROOT "$DARWIN_SDK_ROOT")
set(CMAKE_OSX_DEPLOYMENT_TARGET "26.5")
set(CMAKE_C_COMPILER "$CC")
set(CMAKE_CXX_COMPILER "$CXX")
set(CMAKE_ASM_COMPILER "$CC")
set(CMAKE_AR "${darwinCrossToolchain}/bin/${targetTriple}-ar")
set(CMAKE_RANLIB "${darwinCrossToolchain}/bin/${targetTriple}-ranlib")
set(CMAKE_C_FLAGS_INIT "$common")
set(CMAKE_CXX_FLAGS_INIT "$common -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1")
set(CMAKE_EXE_LINKER_FLAGS_INIT "$PD_LDFLAGS")
set(CMAKE_FIND_ROOT_PATH "$DARWIN_SDK_ROOT" "${libSystem}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF

    # FEXCore only: no Linux frontend, no thunks, no allocator replacement
    cmake -S . -B build -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
      -DCMAKE_BUILD_TYPE=Release \
      -DENABLE_LTO=False \
      -DTUNE_CPU=apple-a10 \
      -DBUILD_TESTING=False \
      -DBUILD_THUNKS=False \
      -DBUILD_FEXCONFIG=False \
      -DENABLE_ASSERTIONS=False \
      -DENABLE_JEMALLOC_GLIBC_ALLOC=False \
      -DENABLE_FEX_ALLOCATOR=False \
      -DOVERRIDE_VERSION=2604 \
      -DOVERRIDE_HASH=0000000000000000000000000000000000000000
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build FEXCore FEXCore_Base JemallocLibs fmt xxhash softfloat_3e cephes_128bit
    bash $pdpolyglotSrc/build-runtime.sh $PWD $PWD/build $PWD/runtime
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    dir=$out/usr/libexec/pdpolyglot
    mkdir -p $dir/x86_64/usr/lib/system
    install -m 755 runtime $dir/runtime
    cp ${x86LibSystem}/usr/lib/dyld ${x86LibSystem}/usr/lib/libSystem.B.dylib $dir/x86_64/usr/lib/
    cp ${x86LibSystem}/usr/lib/system/*.dylib $dir/x86_64/usr/lib/system/
    ${lib.concatMapStringsSep "\n" (p: ''
      cp -P ${p}/usr/lib/*.dylib $dir/x86_64/usr/lib/
    '') x86Libraries}
    ${lib.concatMapStringsSep "\n" (p: ''
      if [ -d ${p}/System/Library/Frameworks ]; then
        mkdir -p $dir/x86_64/System/Library/Frameworks
        cp -a --no-preserve=mode ${p}/System/Library/Frameworks/. $dir/x86_64/System/Library/Frameworks/
      fi
      if [ -d ${p}/usr/lib ]; then
        cp -P ${p}/usr/lib/*.dylib $dir/x86_64/usr/lib/
      fi
    '') x86Frameworks}
    # libSystem answers for these names, as it does on a native system
    for name in libm.dylib libpthread.dylib libc.dylib libdl.dylib; do
      [ -e $dir/x86_64/usr/lib/$name ] || ln -s libSystem.B.dylib $dir/x86_64/usr/lib/$name
    done
    ${lib.optionalString (x86Toolchain != null) ''
      mkdir -p $dir/tests/arm64
      x86cc() {
        ${x86Toolchain}/bin/x86_64-apple-darwin20.4-clang -isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -I${x86LibSystem}/usr/include \
          -fuse-ld=${nativeLdForX86}/bin/ld -nostdlib -L${x86LibSystem}/usr/lib \
          -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${x86LibSystem}/usr/lib/system/libdyld.dylib \
          -Wl,-platform_version,macos,26.5,26.5 -O2 -fblocks "$@" -lSystem
      }
      armcc() {
        $CC -isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -I${libSystem}/usr/include \
          -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
          -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
          -Wl,-platform_version,macos,26.5,26.5 -O2 -fblocks "$@" -lSystem
      }
      for t in translated threads dispatch idle signals; do
        x86cc -o $dir/tests/$t $pdpolyglotSrc/tests/$t.c
        armcc -o $dir/tests/arm64/$t $pdpolyglotSrc/tests/$t.c
      done
      ${lib.optionalString (x86Foundation != null) ''
        x86cc -w -x objective-c -fno-objc-arc -I${x86Objc}/usr/include -I${x86CoreFoundation}/include -I${x86Foundation}/usr/include \
          -L${x86Objc}/usr/lib -L${x86CoreFoundation}/usr/lib -L${x86Foundation}/usr/lib \
          -o $dir/tests/foundation $pdpolyglotSrc/tests/foundation.m -lFoundation -lCoreFoundation -lobjc
      ''}
      ${lib.optionalString (arm64Foundation != null) ''
        armcc -w -x objective-c -fno-objc-arc -I${arm64Objc}/usr/include -I${arm64CoreFoundation}/include -I${arm64Foundation}/usr/include \
          -L${arm64Objc}/usr/lib -L${arm64CoreFoundation}/usr/lib -L${arm64Foundation}/usr/lib \
          -o $dir/tests/arm64/foundation $pdpolyglotSrc/tests/foundation.m -lFoundation -lCoreFoundation -lobjc
      ''}
    ''}
    ${lib.concatMapStringsSep "\n" (p: ''
      mkdir -p $dir/tests
      cp ${p} $dir/tests/
    '') x86TestPrograms}
    chmod -R u+w $out
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "x86_64 Darwin binaries on arm64 PureDarwin through FEXCore";
    license = licenses.mit;
    platforms = platforms.unix;
  };
}
