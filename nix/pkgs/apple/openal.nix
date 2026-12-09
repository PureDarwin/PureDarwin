# SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, cmake
, ninja
, openal
, ioAudioTypes
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, appleSdk
, libSystem
, libcxxDylib
, libcxxabiDylib
, audiotoolbox
, corefoundation
}:

stdenv.mkDerivation {
  pname = "puredarwin-openal";
  inherit (openal) version src;
  nativeBuildInputs = [ cmake ninja ];

  postPatch = ''
    # The bundled fmt allocator uses malloc and free without including cstdlib.
    sed -i '1i#include <cstdlib>' fmt-11.1.1/include/fmt/format.h
    # The CoreAudio backend calls CoreFoundation directly. Our ApplicationServices is header-only.
    substituteInPlace CMakeLists.txt --replace-fail 'AudioUnit,-framework,ApplicationServices' 'AudioUnit,-framework,CoreFoundation'
    mkdir -p puredarwin-headers/IOKit/audio
    cp ${ioAudioTypes} puredarwin-headers/IOKit/audio/IOAudioTypes.h
  '';

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    frameworks="-F${audiotoolbox}/System/Library/Frameworks -F${corefoundation}/System/Library/Frameworks"
    frameworkHeaders="-iframework ${audiotoolbox}/System/Library/Frameworks -iframework ${corefoundation}/System/Library/Frameworks"
    cflags="-U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include -I$PWD/puredarwin-headers $frameworkHeaders"
    ldflags="-fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -lc++ -lc++abi -lSystem $frameworks"

    cmake -S . -B build -G Ninja \
      -DCMAKE_SYSTEM_NAME=Darwin \
      -DCMAKE_SYSTEM_PROCESSOR=${if lib.hasPrefix "arm64-" targetTriple then "aarch64" else "x86_64"} \
      -DCMAKE_C_COMPILER="$cc" \
      -DCMAKE_CXX_COMPILER="$cc++" \
      -DCMAKE_INSTALL_NAME_TOOL=${darwinCrossToolchain}/bin/${targetTriple}-install_name_tool \
      -DCMAKE_C_FLAGS="$cflags" \
      -DCMAKE_CXX_FLAGS="$cflags -Wno-elaborated-enum-base -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1" \
      -DCMAKE_EXE_LINKER_FLAGS="$ldflags" \
      -DCMAKE_SHARED_LINKER_FLAGS="$ldflags" \
      -DCMAKE_FRAMEWORK_PATH="${audiotoolbox}/System/Library/Frameworks;${corefoundation}/System/Library/Frameworks" \
      -DAUDIOUNIT_INCLUDE_DIR=${audiotoolbox}/usr/include \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out/usr" \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DCMAKE_INSTALL_NAME_DIR=/usr/lib \
      -DCMAKE_BUILD_WITH_INSTALL_NAME_DIR=ON \
      -DALSOFT_REQUIRE_COREAUDIO=ON \
      -DALSOFT_BACKEND_OSS=OFF \
      -DALSOFT_OSX_FRAMEWORK=OFF \
      -DALSOFT_EXAMPLES=OFF \
      -DALSOFT_UTILS=OFF \
      -DALSOFT_TESTS=OFF
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    cmake --build build --parallel "$NIX_BUILD_CORES"
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    cmake --install build
    framework="$out/System/Library/Frameworks/OpenAL.framework"
    # Headers is a directory, as in the app-frameworks OpenAL stub, so the two merge into one image
    mkdir -p "$framework/Versions/A/Headers"
    cp "$out"/usr/include/AL/*.h "$framework/Versions/A/Headers/"
    printf 'typedef int openal_framework;\n' > OpenAL.c
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -dynamiclib OpenAL.c \
      -Wl,-install_name,/System/Library/Frameworks/OpenAL.framework/Versions/A/OpenAL \
      -Wl,-reexport_library,"$out/usr/lib/libopenal.1.dylib" \
      -o "$framework/Versions/A/OpenAL"
    ln -s A "$framework/Versions/Current"
    ln -s Versions/Current/OpenAL "$framework/OpenAL"
    ln -s Versions/Current/Headers "$framework/Headers"
    runHook postInstall
  '';

  dontFixup = true;
}
