# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, cmake
, ninja
, pkg-config
, python3
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, nativeMesonTools
, vulkanCts
, zlib
, libpng
, targetTriple ? "arm64-apple-darwin20.4"
, appleSdk
}:

# deqp-vk, the Vulkan CTS runner, for PureDarwin. Nixpkgs' pinned
# VK-GL-CTS source and its prefetched externals (glslang, SPIRV-Tools, amber, ...), built for the
# vulkan_headless target: no window system, the vulkan loader dlopened at /usr/lib/libvulkan.1.dylib.
# On Darwin the video tests build without ffmpeg (their decode paths are Linux and Windows only)
let
  cmakeCpu = if lib.hasPrefix "arm64-" targetTriple then "aarch64" else "x86_64";
in
stdenv.mkDerivation {
  pname = "puredarwin-vulkan-cts";
  inherit (vulkanCts) version src;

  nativeBuildInputs = [ cmake ninja pkg-config python3 ];

  # the externals into external/*/src, as nixpkgs' vulkan-cts lays them out
  prePatch = vulkanCts.prePatch;

  postPatch = ''
    patchShebangs .
    # the headless platform is the linux one: it dlopens the loader by its linux soname
    substituteInPlace framework/platform/lnx/tcuLnxVulkanPlatform.cpp \
      --replace-fail '#define DEQP_VULKAN_LIBRARY_PATH "libvulkan.so.1"' \
                     '#define DEQP_VULKAN_LIBRARY_PATH "/usr/lib/libvulkan.1.dylib"'
    # and its VulkanPlatform implements the LibraryType form of createLibrary, which deDefs.h turns on for
    # windows and unix only: on darwin the base class then wanted the other form and the platform was abstract
    substituteInPlace framework/delibs/debase/deDefs.h \
      --replace-fail '#if ((DE_OS == DE_OS_WIN32) || (DE_OS == DE_OS_UNIX)) && !defined(DEQP_SURFACELESS) && !defined(NULLWS)' \
                     '#if ((DE_OS == DE_OS_WIN32) || (DE_OS == DE_OS_UNIX) || (DE_OS == DE_OS_OSX)) && !defined(DEQP_SURFACELESS) && !defined(NULLWS)'
  '';

  configurePhase = ''
    runHook preConfigure

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    commonFlags="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1"
    linkFlags="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-platform_version,macos,26.5,26.5 -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib -lc++ -lc++abi -lSystem"

    cmake -B build -G Ninja \
      -DCMAKE_SYSTEM_NAME=Darwin \
      -DCMAKE_SYSTEM_PROCESSOR=${cmakeCpu} \
      -DCMAKE_C_COMPILER=${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -DCMAKE_CXX_COMPILER=${darwinCrossToolchain}/bin/${targetTriple}-clang++ \
      -DCMAKE_AR=${darwinCrossToolchain}/bin/${targetTriple}-ar \
      -DCMAKE_RANLIB=${darwinCrossToolchain}/bin/${targetTriple}-ranlib \
      -DCMAKE_INSTALL_NAME_TOOL=${nativeMesonTools}/bin/install_name_tool \
      -DCMAKE_C_FLAGS="$commonFlags" \
      -DCMAKE_CXX_FLAGS="$commonFlags" \
      -DCMAKE_EXE_LINKER_FLAGS="$linkFlags" \
      -DCMAKE_SHARED_LINKER_FLAGS="$linkFlags" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH \
      -DZLIB_INCLUDE_DIR=${zlib}/include -DZLIB_LIBRARY=${zlib}/lib/libz.a \
      -DPNG_PNG_INCLUDE_DIR=${libpng}/include -DPNG_LIBRARY=${libpng}/lib/libpng16.a \
      -DDEQP_TARGET=vulkan_headless \
      -DSELECTED_BUILD_TARGETS=deqp-vk

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build deqp-vk
    runHook postBuild
  '';

  # /usr/local/deqp-vk: the runner, its data archive and the case lists
  installPhase = ''
    runHook preInstall
    d=$out/usr/local/deqp-vk
    mkdir -p $d
    cp build/external/vulkancts/modules/vulkan/deqp-vk $d/
    cp -a build/external/vulkancts/modules/vulkan/vulkan $d/
    cp -a external/vulkancts/mustpass/main/vk-default* $d/ 2>/dev/null || true
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Vulkan CTS (deqp-vk), cross-built for PureDarwin";
    license = licenses.asl20;
    platforms = platforms.unix;
  };
}
