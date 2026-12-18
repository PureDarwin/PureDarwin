# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# ladybird extra dependencies: sdl3 (macos cocoa/metal), curl (h2/brotli/zstd/psl), ffmpeg-ladybird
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
, mesaNox
, coredata
, openssl
, nghttp2
, libpsl
, zlib
, ffmpeg
, ladybirdDeps
, targetTriple ? "x86_64-apple-darwin20.4"
}:

let
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };
  inherit (pkgs) stdenv fetchurl;
  meta.platforms = lib.platforms.unix;

  # curl includes and links no AppKit, Cocoa or MetalKit: it takes the AppKit-free halves of app-frameworks and
  # metal-objc, so an AppKit change does not rebuild it. sdl3 adds AppKit and Cocoa back for SDL_sysurl.m alone
  fwDirs = [
    "${corefoundation}/System/Library/Frameworks"
    "${foundation}/System/Library/Frameworks"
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
    "${appFrameworks.core or appFrameworks}/System/Library/Frameworks"
    "${metalObjc.core or metalObjc}/System/Library/Frameworks"
    "${openglFramework}/System/Library/Frameworks"
    "${systemConfiguration}/System/Library/Frameworks"
    "${coredata}/System/Library/Frameworks"
  ];
  iFwDirs = lib.filter (d: d != "${iokit}/System/Library/Frameworks") fwDirs;
  iFwFlags = lib.concatMapStringsSep " " (d: "-iframework ${d}") iFwDirs;
  lFwFlags = lib.concatMapStringsSep " " (d: "-F${d}") fwDirs;
  sdl3FwDirs = fwDirs ++ [ "${appkit}/System/Library/Frameworks" "${cocoa}/System/Library/Frameworks" ];
  sdl3IFwFlags = lib.concatMapStringsSep " " (d: "-iframework ${d}") (lib.filter (d: d != "${iokit}/System/Library/Frameworks") sdl3FwDirs);
  sdl3LFwFlags = lib.concatMapStringsSep " " (d: "-F${d}") sdl3FwDirs;
in
{
  # sdl3 3.4.20 on the native macos cocoa/metal/iokit path
  sdl3 = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-sdl3";
    version = "3.4.20";
    src = fetchurl {
      url = "https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz";
      sha256 = "07sqz0zgp99ilwr7f0sqvzmrg574cbmg42khg8i5g5gdbgshdfzk";
    };
    nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.pkg-config ];
    dontUseCmakeConfigure = true;
    configurePhase = ''
      runHook preConfigure
      cat > puredarwin-toolchain.cmake <<'EOF'
      ${cross.cmakeToolchain}
      set(CMAKE_OBJC_COMPILER "${cross.cc}")
      set(CMAKE_OBJCXX_COMPILER "${cross.cxx}")
      set(CMAKE_C_FLAGS_INIT "${cross.cflags} ${sdl3IFwFlags} -I${foundation}/usr/include -I${appkit}/usr/include -I${systemConfiguration}/usr/include -I${libobjc}/usr/include -I${mesaNox}/usr/include")
      set(CMAKE_CXX_FLAGS_INIT "${cross.cxxflags} ${sdl3IFwFlags} -I${foundation}/usr/include -I${appkit}/usr/include -I${systemConfiguration}/usr/include -I${libobjc}/usr/include -I${mesaNox}/usr/include")
      set(CMAKE_OBJC_FLAGS_INIT "${cross.cflags} ${sdl3IFwFlags} -I${foundation}/usr/include -I${appkit}/usr/include -I${systemConfiguration}/usr/include -I${libobjc}/usr/include -I${mesaNox}/usr/include")
      set(CMAKE_OBJCXX_FLAGS_INIT "${cross.cxxflags} ${sdl3IFwFlags} -I${foundation}/usr/include -I${appkit}/usr/include -I${systemConfiguration}/usr/include -I${libobjc}/usr/include -I${mesaNox}/usr/include")
      set(CMAKE_EXE_LINKER_FLAGS_INIT "${cross.ldflags} ${sdl3LFwFlags} -L${libobjc}/usr/lib ${cross.cxxlibs} -lobjc -lSystem")
      set(CMAKE_SHARED_LINKER_FLAGS_INIT "${cross.ldflags} ${sdl3LFwFlags} -L${libobjc}/usr/lib ${cross.cxxlibs} -lobjc -lSystem")
      EOF
      cmake -S . -B build -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=$out \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON \
        -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
        -DSDL_VIDEO=OFF -DSDL_RENDER=OFF -DSDL_AUDIO=OFF -DSDL_CAMERA=OFF -DSDL_GPU=OFF -DSDL_DIALOG=OFF -DSDL_METAL=OFF -DSDL_VULKAN=OFF -DSDL_OPENGLES=OFF -DHAVE_FRAMEWORK_GAMECONTROLLER:INTERNAL=0 -DHAVE_FRAMEWORK_COREHAPTICS:INTERNAL=0 -DSDL_TRAY=OFF
      runHook postConfigure
    '';
    buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
    installPhase = "runHook preInstall; ninja -C build install; runHook postInstall";
    dontFixup = true;
    inherit meta;
  };

  # curl with openssl, nghttp2, brotli, zstd, libpsl, zlib, websockets
  curl = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-curl";
    inherit (pkgs.curl) version src;
    nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.pkg-config pkgs.perl ];
    dontUseCmakeConfigure = true;
    configurePhase = ''
      runHook preConfigure
      cat > puredarwin-toolchain.cmake <<'EOF'
      ${cross.cmakeToolchain}
      set(CMAKE_C_FLAGS_INIT "${cross.cflags} ${iFwFlags} -I${systemConfiguration}/usr/include")
      set(CMAKE_EXE_LINKER_FLAGS_INIT "${cross.ldflags} ${lFwFlags} -lSystem")
      set(CMAKE_SHARED_LINKER_FLAGS_INIT "${cross.ldflags} ${lFwFlags} -lSystem")
      EOF
      export PKG_CONFIG_PATH="${lib.makeSearchPath "lib/pkgconfig" [ openssl nghttp2 libpsl zlib ladybirdDeps.brotli ladybirdDeps.zstd ]}"
      export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
      cmake -S . -B build -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=$out \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="${lib.concatStringsSep ";" [ openssl nghttp2 libpsl zlib ladybirdDeps.brotli ladybirdDeps.zstd ]}" \
        -DBUILD_SHARED_LIBS=OFF -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF \
        -DCURL_USE_OPENSSL=ON -DCURL_CA_BUNDLE=/etc/ssl/cert.pem -DCURL_CA_PATH=/etc/ssl/certs -DCURL_USE_LIBPSL=ON -DUSE_NGHTTP2=ON \
        -DCURL_BROTLI=ON -DCURL_ZSTD=ON -DENABLE_WEBSOCKETS=ON \
        -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON -DCURL_USE_LIBSSH2=OFF \
        -DUSE_LIBIDN2=OFF -DCURL_ENABLE_EXPORT_TARGET=ON
      runHook postConfigure
    '';
    buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
    installPhase = "runHook preInstall; ninja -C build install; runHook postInstall";
    dontFixup = true;
    inherit meta;
  };

  # pkg-config adapter exposing puredarwin's videotoolbox ffmpeg as libav*-ladybird
  ffmpeg-ladybird = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-ffmpeg";
    inherit (ffmpeg) version;
    dontUnpack = true;
    installPhase = ''
      mkdir -p $out/lib/pkgconfig
      for f in ${ffmpeg}/usr/lib/pkgconfig/libavcodec.pc ${ffmpeg}/usr/lib/pkgconfig/libavutil.pc ${ffmpeg}/usr/lib/pkgconfig/libswresample.pc; do
        base=$(basename "$f" .pc)
        sed -e "s|^prefix=.*|prefix=${ffmpeg}/usr|" -e "s|^libdir=/usr/lib|libdir=${ffmpeg}/usr/lib|" -e "s|^includedir=/usr/include|includedir=${ffmpeg}/usr/include|" "$f" > "$out/lib/pkgconfig/''${base}-ladybird.pc"
      done
    '';
    dontFixup = true;
    inherit meta;
  };
}
