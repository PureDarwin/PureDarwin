# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# skia (m148) for ladybird on the native macos metal + coretext backend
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
, applicationservices
, metalObjc
, openglFramework
, mesaNox
, coredata
, expat
, fontconfig
, freetype2
, zlib
, ladybirdDeps
, targetTriple ? "x86_64-apple-darwin20.4"
}:

let
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };
  inherit (pkgs) stdenv fetchurl fetchFromGitHub;
  ladybirdSrc = import ./source.nix { inherit fetchFromGitHub; };
  overlay = "${ladybirdSrc}/Meta/CMake/vcpkg/overlay-ports/skia";

  skiaSrc = fetchFromGitHub {
    owner = "google";
    repo = "skia";
    rev = "e7c90ecca9444fe09598f1630ab7cee2c0ee027a";
    hash = "sha256-2+fxWqkNBStoN6l5Y3xMqkwvh69sCU6A//wz8fMnmjY=";
  };
  piexSrc = pkgs.fetchzip {
    url = "https://android.googlesource.com/platform/external/piex/+archive/bb217acdca1cc0c16b704669dd6f91a1b509c406.tar.gz";
    stripRoot = false;
    hash = "sha256-IhAfxlu0UmllihBP9wbg7idT8azlbb9arLKUaZ6qNxY=";
  };
  wuffsSrc = fetchFromGitHub {
    owner = "google";
    repo = "wuffs-mirror-release-c";
    rev = "e3f919ccfe3ef542cfc983a82146070258fb57f8";
    sha256 = "0b04ksbkf4dcm9myvf1sx9aclyh8jbpkrgja3h1chkfjbzcdvgfz";
  };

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
    "${applicationservices}/System/Library/Frameworks"
    "${metalObjc}/System/Library/Frameworks"
    "${openglFramework}/System/Library/Frameworks"
    "${coredata}/System/Library/Frameworks"
  ];
  iFwDirs = lib.filter (d: d != "${iokit}/System/Library/Frameworks") fwDirs;
  iFwList = lib.concatMap (d: [ "-iframework" d ]) iFwDirs;

  commonFlags = [
    "-isysroot" cross.sdk
    "-mmacosx-version-min=26.5"
    "-Qunused-arguments"
    "-U_FORTIFY_SOURCE" "-D_FORTIFY_SOURCE=0"
    "-fno-stack-protector"
    "-isystem" "${libSystem}/usr/include"
    "-isystem" "${foundation}/usr/include"
    "-isystem" "${appkit}/usr/include"
    "-isystem" "${libobjc}/usr/include"
    "-isystem" "${mesaNox}/usr/include"
    "-isystem" "${metalObjc}/usr/local/include/pdmetal"
    "-isystem" "${expat}/include"
    "-isystem" "${fontconfig}/include"
    "-isystem" "${freetype2}/include/freetype2"
    "-isystem" "${ladybirdDeps.harfbuzz}/include/harfbuzz"
    "-isystem" "${ladybirdDeps.icu78}/include"
    "-isystem" "${zlib}/include"
  ] ++ iFwList;

  cxxExtraFlags = [
    "-nostdinc++"
    "-isystem" "${libcxxDylib}/usr/include/c++/v1"
  ];

  # darwin libtool -static shim using cross llvm-ar
  hostLibtool = pkgs.writeShellScriptBin "libtool" ''
    out=""
    objs=""
    while [ $# -gt 0 ]; do
      case "$1" in
        -static|-no_warning_for_no_symbols) shift ;;
        -o) out="$2"; shift 2 ;;
        *) objs="$objs $1"; shift ;;
      esac
    done
    rm -f "$out"
    exec ${cross.ar} rcs "$out" $objs
  '';

  gnList = xs: "[" + lib.concatMapStringsSep "," (x: ''"${x}"'') xs + "]";
in
stdenv.mkDerivation {
  pname = "puredarwin-ladybird-skia";
  version = "148";
  src = skiaSrc;

  patches = map (p: "${overlay}/${p}") [
    "001-bentleyottmann-build.patch"
    "002-graphite.patch"
    "003-vulkan-headers.patch"
    "004-pdfsubsetfont-uwp.patch"
    "005-skparagraph-dllexport.patch"
    "006-use-pkgconfig-to-find-gl.patch"
    "007-dont-use-response-file.patch"
    "008-fix-bsd.patch"
    "009-allow-disabling-lib-dl.patch"
    "010-always-build-pathops.patch"
    "011-skstrendswith-dllexport.patch"
    "012-dawn.patch"
    "013-skcms-dllexport.patch"
    "014-fix-direct3d.patch"
    "015-dont-merge-dmsaa-and-texture-barrier-ops-tasks.patch"
    "016-direct3d-plane-slice.patch"
    "017-metal-draw-uploads.patch"
  ];

  nativeBuildInputs = [ pkgs.gn pkgs.ninja pkgs.python3 pkgs.pkg-config hostLibtool ];

  postPatch = ''
    rm -rf include/third_party/vulkan third_party/dawn
    mkdir -p third_party/externals/piex third_party/externals/wuffs
    cp -r "${piexSrc}/." third_party/externals/piex/
    cp -r "${wuffsSrc}"/. third_party/externals/wuffs/
    chmod -R u+w third_party/externals/wuffs
    substituteInPlace .gn --replace 'script_executable = "python3"' 'script_executable = "${pkgs.python3}/bin/python3"'
  '';

  configurePhase = ''
    runHook preConfigure
    export PKG_CONFIG_PATH="${lib.makeSearchPath "lib/pkgconfig" [ expat fontconfig ladybirdDeps.harfbuzz ladybirdDeps.icu78 zlib ]}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
    gn gen out/Release --args='
      target_os="mac"
      target_cpu="${cross.info.gnCpu}"
      is_official_build=true
      is_debug=false
      is_component_build=false
      cc="${cross.cc}"
      cxx="${cross.cxx}"
      ar="${cross.ar}"
      skia_use_metal=true
      skia_use_fontconfig=true
      skia_use_harfbuzz=true
      skia_use_icu=true
      skia_use_system_expat=true
      skia_use_system_harfbuzz=true
      skia_use_system_icu=true
      skia_use_system_zlib=true
      skia_use_freetype=true
      skia_use_system_freetype2=true
      skia_enable_fontmgr_custom_empty=true
      skia_use_gl=false
      skia_use_vulkan=false
      skia_use_dng_sdk=false
      skia_use_libjpeg_turbo_decode=false
      skia_use_libjpeg_turbo_encode=false
      skia_use_no_jpeg_encode=true
      skia_use_libpng_decode=false
      skia_use_libpng_encode=false
      skia_use_no_png_encode=true
      skia_use_libwebp_decode=false
      skia_use_libwebp_encode=false
      skia_use_no_webp_encode=true
      skia_use_libavif=false
      skia_enable_tools=false
      skia_enable_android_utils=false
      skia_enable_spirv_validation=false
      skia_enable_gpu_debug_layers=false
      skia_use_jpeg_gainmaps=false
      skia_use_lua=false
      skia_use_xps=false
      extra_cflags=${gnList commonFlags}
      extra_cflags_cc=${gnList cxxExtraFlags}
      extra_cflags_objc=${gnList commonFlags}
      extra_cflags_objcc=${gnList (commonFlags ++ cxxExtraFlags)}
    '
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C out/Release :skia :modules
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/lib $out/include/skia $out/share/unofficial-skia $out/share/skia
    cp out/Release/lib*.a $out/lib/
    for dir in include modules src; do
      (cd "$dir" && find . -name '*.h' -exec install -Dm644 {} "$out/include/skia/$dir/{}" \;)
    done
    cp -r $out/include/skia/include/. $out/include/skia/

    cat > $out/share/unofficial-skia/unofficial-skia-config.cmake <<EOF
if(NOT TARGET unofficial::skia::skia)
  add_library(unofficial::skia::skia STATIC IMPORTED)
  set_target_properties(unofficial::skia::skia PROPERTIES
    IMPORTED_LOCATION "$out/lib/libskia.a"
    INTERFACE_INCLUDE_DIRECTORIES "$out/include/skia;$out/include/skia/include"
    INTERFACE_COMPILE_DEFINITIONS "SK_METAL;SK_GANESH"
    INTERFACE_LINK_LIBRARIES "$out/lib/libskia.a;$out/lib/libskcms.a;$out/lib/libskparagraph.a;$out/lib/libskshaper.a;$out/lib/libskunicode_core.a;$out/lib/libskunicode_icu.a;$out/lib/libwuffs.a;$out/lib/libbentleyottmann.a;${expat}/lib/libexpat.a;${ladybirdDeps.harfbuzz}/lib/libharfbuzz.a;${ladybirdDeps.icu78}/lib/libicuuc.a;${ladybirdDeps.icu78}/lib/libicudata.a;${zlib}/lib/libz.a;${freetype2}/lib/libfreetype.dylib;-framework Metal;-framework CoreGraphics;-framework CoreText;-framework CoreFoundation;-framework Foundation;-framework ApplicationServices"
  )
endif()
EOF
    cp "${overlay}/skiaConfig.cmake" $out/share/skia/
    runHook postInstall
  '';

  dontFixup = true;
  # Skia is BSD-3-Clause
  meta = { platforms = lib.platforms.unix; license = lib.licenses.bsd3; };
}
