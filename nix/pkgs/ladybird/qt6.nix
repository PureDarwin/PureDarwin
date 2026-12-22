# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# qtbase 6.11 for ladybird on the native macos cocoa qpa backend
{ lib
, pkgs
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, libobjc
, corefoundation
, foundation
, appkit
, cocoa
, coregraphics
, coretext
, coreservices
, corevideo
, quartzcore
, iosurface
, iokit
, audiotoolbox
, carbon
, applicationservices
, appFrameworks
, metalObjc
, openglFramework
, systemConfiguration
, security
, mesaNox
, glu
, coredata
, zlib
, pcre2
, freetype2
, libjpeg
, libpng
, ladybirdDeps
, targetTriple ? "x86_64-apple-darwin20.4"
}:

let
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };
  inherit (pkgs) stdenv;

  # host shims for apple sdk/xcode queries during cross-compilation
  hostXcrun = pkgs.writeShellScriptBin "xcrun" ''
    while [ $# -gt 0 ]; do
      case "$1" in
        --show-sdk-version|--show-sdk-platform-version) echo "26.5"; exit 0 ;;
        --show-sdk-path) echo "${cross.sdk}"; exit 0 ;;
        --show-sdk-build-version) echo "26A1"; exit 0 ;;
        --find) shift; command -v "$1" || echo "/usr/bin/$1"; exit 0 ;;
        --sdk) shift 2 ;;
        --*) shift ;;
        *) exec "$@" ;;
      esac
    done
    exit 0
  '';
  hostXcodebuild = pkgs.writeShellScriptBin "xcodebuild" ''
    echo "Xcode 26.5"
    echo "Build version 26A1"
  '';

  fwDirs = [
    "${corefoundation}/System/Library/Frameworks"
    "${foundation}/System/Library/Frameworks"
    "${appkit}/System/Library/Frameworks"
    "${cocoa}/System/Library/Frameworks"
    "${coregraphics}/System/Library/Frameworks"
    "${coretext}/System/Library/Frameworks"
    "${coreservices}/System/Library/Frameworks"
    "${corevideo}/System/Library/Frameworks"
    "${quartzcore}/System/Library/Frameworks"
    "${iosurface}/System/Library/Frameworks"
    "${iokit}/System/Library/Frameworks"
    "${audiotoolbox}/System/Library/Frameworks"
    "${carbon}/System/Library/Frameworks"
    "${applicationservices}/System/Library/Frameworks"
    "${appFrameworks}/System/Library/Frameworks"
    "${metalObjc}/System/Library/Frameworks"
    "${openglFramework}/System/Library/Frameworks"
    "${systemConfiguration}/System/Library/Frameworks"
    "${security}/System/Library/Frameworks"
    "${coredata}/System/Library/Frameworks"
  ];
  iFwDirs = lib.filter (d: d != "${iokit}/System/Library/Frameworks") fwDirs;
  iFwFlags = lib.concatMapStringsSep " " (d: "-iframework ${d}") iFwDirs;
  lFwFlags = lib.concatMapStringsSep " " (d: "-F${d}") (lib.filter (d: d != "${applicationservices}/System/Library/Frameworks") fwDirs);
  extraInc = "-isystem ${foundation}/usr/include -isystem ${appkit}/usr/include -isystem ${systemConfiguration}/usr/include -isystem ${libobjc}/usr/include -isystem ${libcxxabiDylib}/usr/include -isystem ${mesaNox}/usr/include -isystem ${./include}";
  prefixPaths = lib.concatStringsSep ";" [
    zlib pcre2 freetype2 libjpeg libpng
    ladybirdDeps.zstd ladybirdDeps.harfbuzz ladybirdDeps.icu78
  ];
in
stdenv.mkDerivation {
  pname = "puredarwin-ladybird-qtbase";
  inherit (pkgs.qt6.qtbase) version src;

  nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.pkg-config pkgs.perl pkgs.python3 pkgs.qt6.qtbase hostXcrun hostXcodebuild ];
  dontUseCmakeConfigure = true;

  configurePhase = ''
    runHook preConfigure
    cat > puredarwin-toolchain.cmake <<EOF
${cross.cmakeToolchain}
set(CMAKE_OBJC_COMPILER "${cross.cc}")
set(CMAKE_OBJCXX_COMPILER "${cross.cxx}")
set(CMAKE_OSX_ARCHITECTURES "${cross.info.arch}" CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "" FORCE)
set(CMAKE_FRAMEWORK_PATH "${lib.concatStringsSep ";" fwDirs}" CACHE STRING "" FORCE)
set(CMAKE_FIND_FRAMEWORK FIRST CACHE STRING "" FORCE)
list(APPEND CMAKE_FIND_ROOT_PATH ${lib.concatMapStringsSep " " (d: "${d}") fwDirs})
set(CMAKE_C_FLAGS_INIT "${cross.cflags} ${iFwFlags} ${extraInc}")
set(CMAKE_CXX_FLAGS_INIT "${cross.cxxflags} ${iFwFlags} ${extraInc}")
set(CMAKE_OBJC_FLAGS_INIT "${cross.cflags} ${iFwFlags} ${extraInc}")
set(CMAKE_OBJCXX_FLAGS_INIT "${cross.cxxflags} ${iFwFlags} ${extraInc}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${cross.ldflags} ${lFwFlags} -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaNox}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${coregraphics}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${appkit}/usr/lib ${cross.cxxlibs} -framework Foundation -framework CoreFoundation -framework ApplicationServices -framework CoreText -lobjc -lSystem")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${builtins.replaceStrings [ "-Wl,-dylinker_install_name,/usr/lib/dyld" ] [ "" ] cross.ldflags} ${lFwFlags} -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaNox}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${coregraphics}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${appkit}/usr/lib ${cross.cxxlibs} -framework Foundation -framework CoreFoundation -framework ApplicationServices -framework CoreText -lobjc -lSystem")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${builtins.replaceStrings [ "-Wl,-dylinker_install_name,/usr/lib/dyld" ] [ "" ] cross.ldflags} ${lFwFlags} -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaNox}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${coregraphics}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${appkit}/usr/lib ${cross.cxxlibs} -framework Foundation -framework CoreFoundation -framework ApplicationServices -framework CoreText -lobjc -lSystem")
EOF
    export PKG_CONFIG_PATH="${lib.makeSearchPath "lib/pkgconfig" [ zlib pcre2 freetype2 libjpeg libpng ladybirdDeps.zstd ladybirdDeps.harfbuzz ladybirdDeps.icu78 ]}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
    cmake -S . -B build -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
      -DQT_HOST_PATH=${pkgs.qt6.qtbase} \
      -DQT_HOST_PATH_CMAKE_DIR=${pkgs.qt6.qtbase}/lib/cmake \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=$out \
      -DCMAKE_PREFIX_PATH="${prefixPaths}" \
      -DBUILD_SHARED_LIBS=ON \
      -DFEATURE_framework=OFF \
      -DQT_BUILD_EXAMPLES=OFF \
      -DQT_BUILD_TESTS=OFF \
      -DQT_BUILD_BENCHMARKS=OFF \
      -DFEATURE_dbus=OFF \
      -DFEATURE_permissions=OFF \
      -DFEATURE_lttng=OFF \
      -DCMAKE_DISABLE_FIND_PACKAGE_LTTngUST=ON \
      -DFEATURE_glib=OFF \
      -DFEATURE_system_libb2=OFF \
      -DCMAKE_DISABLE_FIND_PACKAGE_GLIB2=ON \
      -DCMAKE_DISABLE_FIND_PACKAGE_WrapB2=ON \
      -DFEATURE_sql=OFF \
      -DFEATURE_testlib=OFF \
      -DFEATURE_printsupport=OFF \
      -DFEATURE_vulkan=OFF \
      -DOPENGL_gl_LIBRARY=${openglFramework}/System/Library/Frameworks/OpenGL.framework/OpenGL \
      -DOPENGL_INCLUDE_DIR=${mesaNox}/usr/include \
      -DFEATURE_openssl=OFF \
      -DFEATURE_system_zlib=ON \
      -DFEATURE_system_pcre2=OFF \
      -DFEATURE_system_png=ON \
      -DFEATURE_system_jpeg=ON \
      -DFEATURE_system_freetype=ON \
      -DFEATURE_system_harfbuzz=ON \
      -DFEATURE_system_doubleconversion=OFF \
      -DFEATURE_icu=ON \
      -DFEATURE_zstd=ON \
      -DFEATURE_cocoa=ON \
      -DFEATURE_gui=ON \
      -DFEATURE_widgets=ON \
      -DFEATURE_network=OFF \
      -DFEATURE_dnslookup=OFF \
      -DFEATURE_brotli=OFF \
      -DFEATURE_system_md4c=OFF \
      -DFEATURE_textmarkdownreader=OFF
    runHook postConfigure
  '';

  buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
  installPhase = "runHook preInstall; ninja -C build install; runHook postInstall";
  dontFixup = true;
  dontWrapQtApps = true;
  # Qt's open source edition under LGPL-3.0, so its source goes in the release sources tarball
  meta = { platforms = lib.platforms.unix; license = lib.licenses.lgpl3Only; };
}
