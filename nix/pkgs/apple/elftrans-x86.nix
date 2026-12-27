# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# elftrans-x86: run x86_64 Linux ELFs on arm64 PureDarwin via FEXCore + elftrans syscall translation.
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
, fexSrc
, pkgsMusl
, binutils
, pkgsGnu64
}:

let
  targetInfo = import ../../lib/target-info.nix targetTriple;
  el = ../../../src/Tools/elftrans;
  pdpolyglotSrc = ../../../src/Userspace/Compat/pdpolyglot;
  # the test programs are x86_64 ones on an arm64 machine too, glibc there because its cross compiler is in the cache
  gnu64 = pkgsGnu64.stdenv.cc;
  x86 = stdenv.buildPlatform.isx86_64;
  guestAs = if x86 then "as" else "${gnu64.bintools.bintools_bin}/bin/${gnu64.targetPrefix}as";
  guestLd = if x86 then "ld" else "${gnu64.bintools.bintools_bin}/bin/${gnu64.targetPrefix}ld";
  guestCc = if x86 then "${pkgsMusl.stdenv.cc}/bin/cc -O1 -static-pie"
    else "${gnu64}/bin/${gnu64.targetPrefix}cc -D_GNU_SOURCE -O1 -static-pie -L${pkgsGnu64.glibc.static}/lib";
in
stdenv.mkDerivation {
  pname = "puredarwin-elftrans-x86";
  version = "0.1";

  src = fexSrc;

  nativeBuildInputs = [ cmake ninja python3 binutils ];

  postPatch = ''
    bash ${pdpolyglotSrc}/patch-fex.sh
  '';

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    compat=${pdpolyglotSrc}/fex-compat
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
EOF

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

    mkdir -p obj
    for f in syscalls signals procfs procpeer events net futex fds tty process inotify sysv procnet netlink ns follow; do
      $CC $PD_CFLAGS -DELFTRANS_FEX -I${el} -O2 -Wall -Wextra -c ${el}/$f.c -o obj/$f.o
    done
    $CC $PD_CFLAGS -O2 -I${pdpolyglotSrc}/fex-compat -c ${pdpolyglotSrc}/runtime/LinuxCompat.c -o obj/LinuxCompat.o
    $CXX $PD_CXXFLAGS -std=c++20 -O2 -fno-exceptions -DELFTRANS_FEX \
      -DARCHITECTURE_arm64=1 -DJIT_ARM64 \
      -DFEXCORE_HAS_PRESERVE_ALL_ATTR=1 "-DFEXCORE_PRESERVE_ALL_ATTR=__attribute__((preserve_all))" \
      -DFEX_HAS_PRESERVE_ALL_ATTR=1 "-DFEX_PRESERVE_ALL_ATTR=__attribute__((preserve_all))" \
      -I${pdpolyglotSrc}/fex-compat -include ${pdpolyglotSrc}/fex-compat/pd_fex_compat.h \
      -I${el} -I$PWD/FEXCore/include -I$PWD/build/include -I$PWD/FEXHeaderUtils \
      -I$PWD/External/fmt/include -I$PWD/External/unordered_dense/include -I$PWD/External/range-v3/include \
      -I$PWD/CodeEmitter -I$PWD/build/generated \
      -c ${el}/fex_main.cpp -o obj/fex_main.o

    # 16 KB pagezero triggers a 4 KB VM map on arm64 PureDarwin so non-PIE x86_64 ELFs at 0x400000 load too
    $CXX $PD_LDFLAGS -Wl,-pagezero_size,0x4000 -Wl,-image_base,0x100000000 \
      -o elftrans-x86 obj/*.o \
      build/FEXCore/Source/libFEXCore.a \
      build/FEXCore/Source/libFEXCore_Base.a \
      build/FEXCore/Source/libJemallocLibs.a \
      build/External/fmt/libfmt.a \
      build/External/xxhash/cmake_unofficial/libxxhash.a \
      build/External/SoftFloat-3e/libsoftfloat_3e.a \
      build/External/cephes/libcephes_128bit.a

    # Unmodified x86_64 Linux test programs (no elfaot needed under FEXCore!)
    mkdir -p tests-x86
    ${guestAs} ${el}/hello-linux.S -o tests-x86/hello-linux.o
    ${guestLd} -pie --no-dynamic-linker -e _start -o tests-x86/hello-linux tests-x86/hello-linux.o
    for t in musl-threads signals abort syscalls process proc net; do
      ${guestCc} ${el}/hello-$t.c -o tests-x86/hello-$t
    done
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 elftrans-x86 $out/usr/libexec/elftrans/x86_64
    for t in hello-linux hello-musl-threads hello-signals hello-abort hello-syscalls hello-process hello-proc hello-net; do
      install -Dm755 tests-x86/$t $out/usr/share/elftrans/x86_64/$t
    done
    runHook postInstall
  '';

  dontFixup = true;
  passthru.licenceSrcs = [ pkgsMusl.musl.src ];
  meta = with lib; {
    description = "Run x86-64 Linux ELFs on arm64 PureDarwin through FEXCore";
    license = with licenses; [ mpl20 bsd2 mit ];
    platforms = platforms.unix;
  };
}
