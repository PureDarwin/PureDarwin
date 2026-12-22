# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# native ladybird browser on the unmodified macos path (metal, coretext, mach ipc, qt6 cocoa)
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
, expat
, fontconfig
, freetype2
, libjpeg
, libpng
, libpsl
, openssl
, nghttp2
, sqlite
, libeditStatic
, ncurses
, ladybirdDeps
, ladybirdExtraDeps
, ladybird-rust
, ladybird-angle
, ladybird-skia
, ladybird-qtbase
, targetTriple ? "x86_64-apple-darwin20.4"
# clang's -mcpu for a build for one board's cores (nix/boards.nix), null for the generic build
, cpu ? null
}:

let
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };
  inherit (pkgs) stdenv fetchurl fetchFromGitHub writeShellScriptBin;
  ladybirdSrc = import ./source.nix { inherit fetchFromGitHub; };
  # the cc crate reads CFLAGS_<target> with the dashes as underscores
  rustEnvSuffix = builtins.replaceStrings [ "-" ] [ "_" ] cross.info.rustTarget;
  # the patched LibJS build script emits fjcvtzs only when these flags give the cpu FEAT_JSCVT
  rustCcExtra = lib.optionalString (cpu != null) " -mcpu=${cpu}";

  cargoDeps = pkgs.rustPlatform.fetchCargoVendor {
    src = ladybirdSrc;
    hash = "sha256-wszcuzCoD1Kf/Tmk4eNq9iwcgQ34UfY47D78p9bCnU4=";
  };

  notoRev = "8998f5dd683424a73e2314a8c1f1e359c19e8742";
  notoFont = fetchurl {
    url = "https://raw.githubusercontent.com/googlefonts/noto-emoji/${notoRev}/fonts/Noto-COLRv1.ttf";
    sha256 = "0ae57fe58645638523ba35f388d93739d292539a9acb84df5700c81b1e1a28d2";
  };
  notoLicense = fetchurl {
    url = "https://raw.githubusercontent.com/googlefonts/noto-emoji/${notoRev}/fonts/LICENSE";
    sha256 = "6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2";
  };
  hstsJson = fetchurl {
    url = "https://raw.githubusercontent.com/chromium/chromium/main/net/http/transport_security_state_static.json";
    sha256 = "1nqjk89kmq8dd7nwrq8z1q36dszgcpr7dk5112fpgxayx293n9f4";
  };

  # host stubs for macos app bundle post-build commands invoked by upstream cmake
  hostIconutil = writeShellScriptBin "iconutil" ''
    out=""
    while [ $# -gt 0 ]; do
      if [ "$1" = "--output" ] || [ "$1" = "-o" ]; then out="$2"; shift 2; else shift; fi
    done
    [ -n "$out" ] && mkdir -p "$(dirname "$out")" && touch "$out"
  '';
  hostCodesign = writeShellScriptBin "codesign" ''
    exit 0
  '';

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
  extraInc = "-isystem ${foundation}/usr/include -isystem ${appkit}/usr/include -isystem ${systemConfiguration}/usr/include -isystem ${libobjc}/usr/include -isystem ${libcxxabiDylib}/usr/include -isystem ${mesaNox}/usr/include -isystem ${ladybirdDeps.mimalloc}/include -isystem ${ladybirdDeps.harfbuzz}/include -isystem ${./include}";

  depList = [
    ladybirdDeps.simdjson
    ladybirdDeps.simdutf
    ladybirdDeps."fast-float"
    ladybirdDeps.zmij
    ladybirdDeps.wuffs
    ladybirdDeps."llvm-libc"
    ladybirdDeps.pdfjs
    ladybirdDeps.mimalloc
    ladybirdDeps.brotli
    ladybirdDeps.zstd
    ladybirdDeps.tiff
    ladybirdDeps.libyuv
    ladybirdDeps.opus
    ladybirdDeps.dav1d
    ladybirdDeps.libavif
    ladybirdDeps.icu78
    ladybirdDeps.libwebp
    ladybirdDeps.harfbuzz
    ladybirdExtraDeps.sdl3
    ladybirdExtraDeps.curl
    ladybirdExtraDeps.ffmpeg-ladybird
    ladybird-angle
    ladybird-skia
    ladybird-qtbase
    zlib
    expat
    fontconfig
    freetype2
    libjpeg
    libpng
    libpsl
    openssl
    nghttp2
    sqlite
    libeditStatic
    ncurses
  ];
  depLibFlags = lib.concatMapStringsSep " " (d: "-L${d}/lib") depList;
in
stdenv.mkDerivation ({
  pname = "puredarwin-ladybird${lib.optionalString (cpu != null) "-${cpu}"}";
  version = "0.1";
  src = ladybirdSrc;

  nativeBuildInputs = [
    pkgs.cmake
    pkgs.ninja
    pkgs.pkg-config
    pkgs.python3
    pkgs.perl
    pkgs.git
    pkgs.qt6.qtbase
    ladybird-rust
    hostIconutil
    hostCodesign
    hostXcrun
    hostXcodebuild
  ];
  dontUseCmakeConfigure = true;

  configurePhase = ''
    runHook preConfigure

    # offline cargo vendor config
    export CFLAGS_${rustEnvSuffix}="-isysroot ${cross.sdk} -mmacosx-version-min=26.5 -I${libSystem}/usr/include${rustCcExtra}"
    export CXXFLAGS_${rustEnvSuffix}="-isysroot ${cross.sdk} -mmacosx-version-min=26.5 -I${libSystem}/usr/include${rustCcExtra}"
    export CARGO_HOME=$PWD/.cargo-home
    mkdir -p $CARGO_HOME
    cat > $CARGO_HOME/config.toml <<EOF
[source.crates-io]
replace-with = "vendored-sources"

[source.vendored-sources]
directory = "${cargoDeps}/source-registry-0"

[target.${cross.info.rustTarget}]
linker = "${ladybird-rust}/bin/pd-darwin-linker"
EOF
    export CARGO_NET_OFFLINE=true

    # offline asset cache for noto emoji and hsts preload
    export LADYBIRD_CACHE=$PWD/.ladybird-cache
    mkdir -p "$LADYBIRD_CACHE/NotoEmoji/${notoRev}" "$LADYBIRD_CACHE/HSTSPreload"
    cp "${notoFont}" "$LADYBIRD_CACHE/NotoEmoji/${notoRev}/Noto-COLRv1.ttf"
    cp "${notoLicense}" "$LADYBIRD_CACHE/NotoEmoji/${notoRev}/LICENSE"
    cp "${hstsJson}" "$LADYBIRD_CACHE/HSTSPreload/transport_security_state_static.json"

    cat > puredarwin-toolchain.cmake <<EOF
${cross.cmakeToolchain}
set(CMAKE_OBJC_COMPILER "${cross.cc}")
set(CMAKE_OBJCXX_COMPILER "${cross.cxx}")
set(CMAKE_OSX_ARCHITECTURES "${cross.info.arch}" CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "26.5" CACHE STRING "" FORCE)
set(CMAKE_FIND_FRAMEWORK FIRST CACHE STRING "" FORCE)
list(APPEND CMAKE_FIND_ROOT_PATH ${lib.concatMapStringsSep " " (d: "${d}") (depList ++ [ corefoundation foundation appkit cocoa coregraphics coretext coreservices corevideo quartzcore iosurface iokit audiotoolbox carbon appFrameworks metalObjc openglFramework systemConfiguration security coredata ])})
set(CMAKE_FRAMEWORK_PATH "${lib.concatStringsSep ";" (lib.filter (d: d != "${applicationservices}/System/Library/Frameworks") fwDirs)}" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_INIT "${cross.cflags} ${iFwFlags} ${extraInc}")
set(CMAKE_CXX_FLAGS_INIT "${cross.cxxflags} -Wno-error=nonnull -Wno-error=suggest-override -Wno-error=auto-var-id ${iFwFlags} ${extraInc}")
set(CMAKE_OBJC_FLAGS_INIT "${cross.cflags} ${iFwFlags} ${extraInc}")
set(CMAKE_OBJCXX_FLAGS_INIT "${cross.cxxflags} -Wno-error=nonnull -Wno-error=suggest-override -Wno-error=auto-var-id ${iFwFlags} ${extraInc}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${cross.ldflags} ${lFwFlags} -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib -Wl,-dylib_file,/usr/lib/libCoreDataObjC.dylib:${coredata}/usr/lib/libCoreDataObjC.dylib -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaNox}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${coregraphics}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${appkit}/usr/lib -L${appFrameworks}/usr/lib ${depLibFlags} ${cross.cxxlibs} -framework GameController -framework CoreHaptics -lncurses -lobjc -lSystem")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${builtins.replaceStrings [ "-Wl,-dylinker_install_name,/usr/lib/dyld" ] [ "" ] cross.ldflags} ${lFwFlags} -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib -Wl,-dylib_file,/usr/lib/libCoreDataObjC.dylib:${coredata}/usr/lib/libCoreDataObjC.dylib -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaNox}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${coregraphics}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${appkit}/usr/lib -L${appFrameworks}/usr/lib ${depLibFlags} ${cross.cxxlibs} -framework GameController -framework CoreHaptics -Wl,-unexported_symbol,_OPENSSL_cpuid_setup -lncurses -lobjc -lSystem")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${builtins.replaceStrings [ "-Wl,-dylinker_install_name,/usr/lib/dyld" ] [ "" ] cross.ldflags} ${lFwFlags} -Wl,-dylib_file,/usr/lib/libCoreGraphicsObjC.dylib:${coregraphics}/usr/lib/libCoreGraphicsObjC.dylib -Wl,-dylib_file,/usr/lib/libCoreDataObjC.dylib:${coredata}/usr/lib/libCoreDataObjC.dylib -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaNox}/usr/lib/libGL.1.dylib -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${glu}/usr/lib/libGLU.1.dylib -Wl,-dylib_file,/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox:${carbon}/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox -L${libobjc}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${coregraphics}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib -L${appkit}/usr/lib -L${appFrameworks}/usr/lib ${depLibFlags} ${cross.cxxlibs} -framework GameController -framework CoreHaptics -lncurses -lobjc -lSystem")
EOF

    export PKG_CONFIG_PATH="${lib.makeSearchPath "lib/pkgconfig" depList}:${lib.makeSearchPath "share/pkgconfig" depList}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"

    cmake -S . -B build -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
      -DQT_HOST_PATH=${pkgs.qt6.qtbase} \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=$out \
      -DCMAKE_PREFIX_PATH="${lib.concatStringsSep ";" depList}" \
      -DRUST_TARGET_TRIPLE=${cross.info.rustTarget} \
      -DLADYBIRD_CACHE_DIR="$LADYBIRD_CACHE" \
      -DENABLE_NETWORK_DOWNLOADS=OFF \
      -DLADYBIRD_ENABLE_UPDATE_CHECK=OFF \
      -DLADYBIRD_ENABLE_CPPTRACE=OFF \
      -DLADYBIRD_ENABLE_CCACHE=OFF \
      -DBUILD_TESTING=OFF \
      -DENABLE_GUI_TARGETS=ON \
      -DLLVM_LIBC_INCLUDE_DIR="${ladybirdDeps."llvm-libc"}/include" \
      -DWUFFS_INCLUDE_DIR="${ladybirdDeps.wuffs}/include" \
      -DOPENGL_gl_LIBRARY="${openglFramework}/System/Library/Frameworks/OpenGL.framework/OpenGL" \
      -DOPENGL_opengl_LIBRARY="${openglFramework}/System/Library/Frameworks/OpenGL.framework/OpenGL"
    runHook postConfigure
  '';

  buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
  installPhase = ''
    runHook preInstall
    ninja -C build install
    app="$out/bundle/Ladybird.app/Contents"
    rm -rf "$app/lib"
    mkdir -p "$app/lib" "$app/PlugIns" "$app/Resources"
    cp -a $out/lib/liblagom-*.dylib "$app/lib/"
    cp -a ${ladybird-qtbase}/lib/libQt6*.dylib "$app/lib/"
    cp -a ${ladybird-qtbase}/plugins/* "$app/PlugIns/"
    cat > "$app/Resources/qt.conf" <<QTCONF
[Paths]
Plugins = PlugIns
QTCONF
    runHook postInstall
  '';
  dontFixup = true;
  dontWrapQtApps = true;
  passthru = { inherit cargoDeps; };
  # Ladybird is BSD-2-Clause, as upstream's LICENSE
  meta = { platforms = lib.platforms.unix; license = lib.licenses.bsd2; };
} // lib.optionalAttrs (cross.info.arch == "arm64") {
  # upstream emits fjcvtzs on every Apple arm64 target, not every arm64 board has FEAT_JSCVT
  patches = [ ./patches/libjs-jscvt-from-compiler.patch ];
})
