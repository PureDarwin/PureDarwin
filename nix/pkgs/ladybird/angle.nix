# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# angle (chromium/7258) for ladybird on the native macos metal backend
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
, coredata
, mesaNox
, zlib
, targetTriple ? "x86_64-apple-darwin20.4"
}:

let
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };
  inherit (pkgs) stdenv fetchurl fetchFromGitHub;
  ladybirdSrc = import ./source.nix { inherit fetchFromGitHub; };
  overlay = "${ladybirdSrc}/Meta/CMake/vcpkg/overlay-ports/angle";

  angleCommit = "d9fc4a372074b1079c193c422fc4a180e79b6636";
  angleVersion = "7258";
  angleSrc = fetchFromGitHub {
    owner = "google";
    repo = "angle";
    rev = angleCommit;
    hash = "sha256-Sz0YYd7dVovpLR601UhDCTkn3LVBAdAmaIQ6u68w9oc=";
  };
  angleZlibSrc = pkgs.fetchzip {
    url = "https://chromium.googlesource.com/chromium/src/third_party/zlib/+archive/4028ebf8710ee39d2286cb0f847f9b95c59f84d8.tar.gz";
    stripRoot = false;
    hash = "sha256-MEUIIrlH4gBebO58sPhPLbRX+BeXo1SelJqhZAQk+wQ=";
  };
  webkitCommit = "0742522b24152262b04913242cb0b3c48de92ba0";
  gniToCmake = fetchurl {
    url = "https://github.com/WebKit/WebKit/raw/${webkitCommit}/Source/ThirdParty/ANGLE/gni-to-cmake.py";
    sha256 = "1gb8c7z7v0sciak5alx7d4qmpvwy3ipmwmg0jlc5cafayycp0zv8";
  };
  wkIncludeCmake = fetchurl {
    url = "https://github.com/WebKit/WebKit/raw/${webkitCommit}/Source/ThirdParty/ANGLE/include/CMakeLists.txt";
    sha256 = "0xs4np5b9hrk7s71al66v0ghcq1dab8wf0g5ci9q0h44ai9mi1f7";
  };
  py = pkgs.python3.withPackages (ps: [ ps.ply ]);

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
  iFwFlags = lib.concatMapStringsSep " " (d: "-iframework ${d}") iFwDirs;
  lFwFlags = lib.concatMapStringsSep " " (d: "-F${d}") fwDirs;
  extraInc = "-isystem ${foundation}/usr/include -isystem ${appkit}/usr/include -isystem ${libobjc}/usr/include -isystem ${mesaNox}/usr/include";
in
stdenv.mkDerivation {
  pname = "puredarwin-ladybird-angle";
  version = angleVersion;
  src = angleSrc;

  patches = [
    "${overlay}/001-fix-builder-error.patch"
    "${overlay}/002-bsd-support.patch"
  ];

  nativeBuildInputs = [ pkgs.cmake pkgs.ninja py ];
  dontUseCmakeConfigure = true;

  postPatch = ''
    # generate angle_commit.h and ANGLEShaderProgramVersion.h from ladybird overlay templates
    shortHash="${builtins.substring 0 12 angleCommit}"
    for tpl in angle_commit.h ANGLEShaderProgramVersion.h; do
      sed \
        -e "s/^#cmakedefine /#define /g" \
        -e "s/@ANGLE_COMMIT_HASH@/$shortHash/g" \
        -e "s/@ANGLE_COMMIT_HASH_SIZE@/12/g" \
        -e "s/@ANGLE_COMMIT_DATE@/invalid-date/g" \
        -e "s/@ANGLE_REVISION@/${angleVersion}/g" \
        -e "s/@ANGLE_PROGRAM_VERSION@/$shortHash/g" \
        -e "s/@ANGLE_PROGRAM_VERSION_HASH_SIZE@/12/g" \
        "${overlay}/$tpl.in" > "$tpl"
      cp "$tpl" "src/common/$tpl"
    done

    cp "${overlay}/unofficial-angle-config.cmake" .
    cp "${wkIncludeCmake}" include/CMakeLists.txt
    cp "${overlay}"/cmake-buildsystem/CMakeLists.txt .
    cp "${overlay}"/cmake-buildsystem/*.cmake .
    mkdir -p cmake
    cp "${overlay}"/cmake-buildsystem/cmake/*.cmake cmake/

    # unpack chromium third_party/zlib
    rm -rf third_party/zlib
    mkdir -p third_party/zlib
    cp -r "${angleZlibSrc}/." third_party/zlib/

    # convert gn/gni build files to cmake
    python3 "${gniToCmake}" src/compiler.gni Compiler.cmake
    python3 "${gniToCmake}" src/libGLESv2.gni GLESv2.cmake
    python3 "${gniToCmake}" src/libANGLE/renderer/d3d/BUILD.gn D3D.cmake --prepend src/libANGLE/renderer/d3d/
    python3 "${gniToCmake}" src/libANGLE/renderer/gl/BUILD.gn GL.cmake --prepend src/libANGLE/renderer/gl/
    python3 "${gniToCmake}" src/libANGLE/renderer/metal/BUILD.gn Metal.cmake --prepend src/libANGLE/renderer/metal/
  '';

  configurePhase = ''
    runHook preConfigure
    cat > puredarwin-toolchain.cmake <<EOF
${cross.cmakeToolchain}
set(CMAKE_OBJC_COMPILER "${cross.cc}")
set(CMAKE_OBJCXX_COMPILER "${cross.cxx}")
set(CMAKE_C_FLAGS_INIT "${cross.cflags} ${iFwFlags} ${extraInc}")
set(CMAKE_CXX_FLAGS_INIT "${cross.cxxflags} ${iFwFlags} ${extraInc}")
set(CMAKE_OBJC_FLAGS_INIT "${cross.cflags} ${iFwFlags} ${extraInc}")
set(CMAKE_OBJCXX_FLAGS_INIT "${cross.cxxflags} ${iFwFlags} ${extraInc}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${cross.ldflags} ${lFwFlags} -L${libobjc}/usr/lib ${cross.cxxlibs} -lobjc -lSystem")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${cross.ldflags} ${lFwFlags} -L${libobjc}/usr/lib ${cross.cxxlibs} -lobjc -lSystem")
EOF
    cmake -S . -B build -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=$out \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DCMAKE_PREFIX_PATH="${zlib}" \
      -DBUILD_SHARED_LIBS=OFF \
      -DANGLE_IS_64_BIT_CPU=1 \
      -DPORT=Mac \
      -DANGLE_USE_D3D11_COMPOSITOR_NATIVE_WINDOW=OFF \
      -DVCPKG_TARGET_IS_WINDOWS=OFF \
      -DUSE_METAL=ON
    runHook postConfigure
  '';

  buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
  installPhase = ''
    runHook preInstall
    ninja -C build install
    runHook postInstall
  '';
  dontFixup = true;
  # ANGLE is BSD-3-Clause
  meta = { platforms = lib.platforms.unix; license = lib.licenses.bsd3; };
}
