# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Ladybird's small third-party dependencies, cross-built for PureDarwin as static
# archives (CMake config files included) at the versions Ladybird's vcpkg.json pins.
# Skia, ICU 78, FFmpeg and Qt are not here: see ~/pd-plan/ladybird-port.txt.
{ lib
, pkgs
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, corefoundation
, coregraphics
, coretext
, applicationservices
, targetTriple ? "x86_64-apple-darwin20.4"
}:

let
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };

  inherit (pkgs) stdenv fetchurl;

  meta = {
    platforms = lib.platforms.unix;
  };

  gh = owner: repo: ref: sha256: fetchurl {
    url = "https://github.com/${owner}/${repo}/archive/${ref}.tar.gz";
    name = "${repo}-${ref}.tar.gz";
    inherit sha256;
  };

  mkCMakeStatic = { pname, version, src, patches ? [ ], cmakeDir ? ".", cmakeFlags ? [ ], deps ? [ ], postInstall ? "" }:
    stdenv.mkDerivation {
      pname = "puredarwin-ladybird-${pname}";
      inherit version src patches;
      nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.pkg-config ];
      dontUseCmakeConfigure = true;
      configurePhase = ''
        runHook preConfigure
        cat > puredarwin-toolchain.cmake <<'EOF'
        ${cross.cmakeToolchain}
        EOF
        export PKG_CONFIG_PATH="${lib.makeSearchPath "lib/pkgconfig" deps}"
        export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
        cmake -S ${cmakeDir} -B build -G Ninja \
          -DCMAKE_TOOLCHAIN_FILE=$PWD/puredarwin-toolchain.cmake \
          -DCMAKE_BUILD_TYPE=Release \
          -DCMAKE_INSTALL_PREFIX=$out \
          -DCMAKE_INSTALL_LIBDIR=lib \
          -DCMAKE_PREFIX_PATH="${lib.concatStringsSep ";" deps}" \
          -DBUILD_SHARED_LIBS=OFF \
          -DBUILD_TESTING=OFF \
          ${lib.escapeShellArgs cmakeFlags}
        runHook postConfigure
      '';
      buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
      installPhase = "runHook preInstall; ninja -C build install; runHook postInstall";
      inherit postInstall;
      dontFixup = true;
      inherit meta;
    };
in
rec {
  simdjson = mkCMakeStatic {
    pname = "simdjson";
    version = "5.1.1";
    src = fetchurl {
      url = "https://github.com/simdjson/simdjson/archive/refs/tags/v5.1.1.tar.gz";
      sha256 = "1rpkjyzks1pgcq3d5s6m7hi1ncw456kmgw05fyzhphhkjqwzlsfn";
    };
    cmakeFlags = [ "-DSIMDJSON_DEVELOPER_MODE=OFF" "-DSIMDJSON_ENABLE_THREADS=ON" ];
  };

  simdutf = mkCMakeStatic {
    pname = "simdutf";
    version = "9.5.0";
    src = gh "simdutf" "simdutf" "v9.5.0" "1cvlfq27wzqrwsc13i33zsg6lsk65qn1mbqnf473g8r4cbg72fl3";
    cmakeFlags = [ "-DSIMDUTF_TESTS=OFF" "-DSIMDUTF_TOOLS=OFF" "-DSIMDUTF_BENCHMARKS=OFF" "-DSIMDUTF_ICONV=OFF" ];
  };

  # header only
  fast-float = mkCMakeStatic {
    pname = "fast-float";
    version = "8.3.3";
    src = gh "fastfloat" "fast_float" "v8.3.3" "0i92161jxykvxn832bgfdam90jaaz9qrivgjz8c84g49a7q9bmjd";
    cmakeFlags = [ "-DFASTFLOAT_TEST=OFF" ];
  };

  zmij = mkCMakeStatic {
    pname = "zmij";
    version = "1.2";
    src = gh "vitaut" "zmij" "v1.2" "13r6n03jsf2mj2p5hngixhh1vyiy9w70ampnnvamiczs169irq8k";
    patches = [ ./patches/zmij-explicit-array-sizes.patch ];
    cmakeFlags = [ "-DZMIJ_TEST=OFF" "-DZMIJ_EXAMPLE=OFF" ];
  };

  # A single C file compiled into the including translation unit, installed as a header.
  wuffs = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-wuffs";
    version = "0.3.5";
    src = gh "google" "wuffs-mirror-release-c" "v0.3.5" "196dpcrk1xick51jjfvb3rpj49dnz7ygrsblfbnmscvzy4iqrwdv";
    dontConfigure = true;
    dontBuild = true;
    installPhase = ''
      install -Dm644 release/c/wuffs-v0.3.c $out/include/wuffs/wuffs-v0.3.c
    '';
    dontFixup = true;
    inherit meta;
  };

  # The math headers of LLVM libc, header only, at the commit Ladybird pins.
  llvm-libc = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-llvm-libc";
    version = "0-unstable-e54169423e7e";
    src = gh "llvm" "llvm-project" "e54169423e7ee5d8b41c2f1b6f7a59000c901ee0" "074cc072ixlgs7l14ha1pllzqbd341wrq47i7y7125npa8byagnv";
    unpackPhase = ''
      tar xzf $src --wildcards '*/libc/*'
      sourceRoot=$(echo llvm-project-*/libc)
    '';
    dontConfigure = true;
    dontBuild = true;
    installPhase = ''
      for d in hdr include shared src/__support src/string/memory_utils; do
        (find $d -name '*.h' -print0 | while IFS= read -r -d "" f; do
          install -Dm644 "$f" "$out/include/llvm-libc/$f"
        done)
      done
    '';
    dontFixup = true;
    inherit meta;
  };

  # Prebuilt JavaScript viewer, patched to load from Ladybird's resource URLs.
  pdfjs = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-pdfjs";
    version = "6.5.438";
    src = fetchurl {
      url = "https://github.com/mozilla/pdf.js/releases/download/v6.5.438/pdfjs-6.5.438-dist.zip";
      sha256 = "18bb1i4yahn9xmxqhpq5lhjaajgmlxwc3b826lz884cr3ni9pgpw";
    };
    nativeBuildInputs = [ pkgs.unzip ];
    sourceRoot = ".";
    patches = [ ./patches/pdfjs-ladybird-embed.patch ];
    dontConfigure = true;
    dontBuild = true;
    installPhase = ''
      mkdir -p $out/share/pdfjs/build $out/share/pdfjs/web
      cp build/*.mjs $out/share/pdfjs/build/
      cp web/viewer.html web/viewer.mjs web/viewer.css $out/share/pdfjs/web/
      cp -R web/images web/wasm web/locale $out/share/pdfjs/web/
      for d in web/cmaps web/standard_fonts web/iccs; do [ -d "$d" ] && cp -R "$d" $out/share/pdfjs/web/; done
    '';
    dontFixup = true;
    inherit meta;
  };

  mimalloc = mkCMakeStatic {
    pname = "mimalloc";
    version = "2.2.7";
    src = gh "microsoft" "mimalloc" "v2.2.7" "15ba8nnaq862ngvdlq5bah9aayxl92hfjj9fzxmjg0d60ycxh3lf";
    patches = [ ./patches/mimalloc-pkgconfig-cxx.diff ./patches/mimalloc-medium-pages.diff ];
    cmakeFlags = [
      "-DMI_SECURE=ON" "-DMI_OVERRIDE=OFF" "-DMI_USE_CXX=ON" "-DMI_BUILD_OBJECT=OFF"
      "-DMI_BUILD_TESTS=OFF" "-DMI_BUILD_STATIC=ON" "-DMI_BUILD_SHARED=OFF"
      "-DMI_INSTALL_TOPLEVEL=ON" "-DMI_DEBUG_FULL=OFF" "-DMI_NO_PADDING=ON"
    ];
    postInstall = "ln -s libmimalloc-secure.a $out/lib/libmimalloc.a";
  };

  brotli = mkCMakeStatic {
    pname = "brotli";
    version = "1.2.1";
    src = gh "google" "brotli" "v1.2.1" "13vypxkiyqxqjz30sz16r1wgywrzixsc643xpfp57i4dlw8mvlwq";
    cmakeFlags = [ "-DBROTLI_BUILD_TOOLS=OFF" "-DBROTLI_DISABLE_TESTS=ON" ];
  };

  zstd = mkCMakeStatic {
    pname = "zstd";
    inherit (pkgs.zstd) version src;
    cmakeDir = "build/cmake";
    cmakeFlags = [
      "-DZSTD_BUILD_PROGRAMS=OFF" "-DZSTD_BUILD_SHARED=OFF" "-DZSTD_BUILD_STATIC=ON"
      "-DZSTD_BUILD_TESTS=OFF" "-DZSTD_MULTITHREAD_SUPPORT=ON"
    ];
  };

  tiff = mkCMakeStatic {
    pname = "tiff";
    version = "4.7.2";
    src = fetchurl {
      url = "https://download.osgeo.org/libtiff/tiff-4.7.2.tar.gz";
      sha256 = "0snzzx2p2bsiq1nihb1ylgv40cxqf0slz1pv38bhcipf1b8xfav7";
    };
    deps = [ zstd ];
    cmakeFlags = [
      "-Dtiff-tools=OFF" "-Dtiff-tests=OFF" "-Dtiff-contrib=OFF" "-Dtiff-docs=OFF"
      "-Dzstd=ON" "-Dzlib=OFF" "-Djpeg=OFF" "-Dold-jpeg=OFF" "-Djbig=OFF"
      "-Dlerc=OFF" "-Dlzma=OFF" "-Dwebp=OFF" "-Dlibdeflate=OFF" "-Dcxx=OFF"
    ];
  };

  libyuv = mkCMakeStatic {
    pname = "libyuv";
    inherit (pkgs.libyuv) version src;
    cmakeFlags = [ "-DLIBYUV_BUILD_TESTS=OFF" ];
  };

  opus = mkCMakeStatic {
    pname = "opus";
    inherit (pkgs.libopus) version src;
    cmakeFlags = [ "-DOPUS_BUILD_PROGRAMS=OFF" "-DOPUS_BUILD_TESTING=OFF" ];
  };

  # Plain C fallbacks for now: the x86 assembly needs nasm wired into the cross file.
  dav1d = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-dav1d";
    version = "1.5.4";
    src = gh "videolan" "dav1d" "1.5.4" "01zcpcb74w8792f10nlwx38ys8psa6m3qr6g7b89pv1q5lyvdmd1";
    nativeBuildInputs = [ pkgs.meson pkgs.ninja pkgs.pkg-config ];
    dontUseMesonConfigure = true;
    configurePhase = ''
      runHook preConfigure
      cat > cross.ini <<'EOF'
      ${cross.mesonCrossFile { }}
      EOF
      meson setup build --cross-file cross.ini --prefix=$out --libdir=lib \
        --buildtype=release --default-library=static \
        -Denable_asm=false -Denable_tools=false -Denable_tests=false -Denable_examples=false
      runHook postConfigure
    '';
    buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
    installPhase = "runHook preInstall; ninja -C build install; runHook postInstall";
    dontFixup = true;
    inherit meta;
  };

  # libavif merges its archives with `xcrun libtool -static` on Darwin: a shim does it with ar.
  libavif = (mkCMakeStatic {
    pname = "libavif";
    version = "1.4.2";
    src = gh "AOMediaCodec" "libavif" "v1.4.2" "07cjcs1nvnyw6vfn4n9k6fn77gbj5pf53db8s8qsd98b6j3m4r1b";
    deps = [ dav1d libyuv ];
    cmakeFlags = [
      "-DAVIF_CODEC_DAV1D=SYSTEM" "-DAVIF_BUILD_APPS=OFF" "-DAVIF_BUILD_TESTS=OFF"
      "-DAVIF_LIBYUV=SYSTEM" "-DAVIF_LIBSHARPYUV=OFF" "-DAVIF_LIBXML2=OFF" "-DAVIF_JPEG=OFF" "-DAVIF_ZLIBPNG=OFF"
    ];
    postInstall = ''
      mkdir -p $out/lib/cmake/libavif
      cat > $out/lib/cmake/libavif/libavif-config.cmake <<EOF
if(NOT TARGET avif)
  add_library(avif STATIC IMPORTED)
  set_target_properties(avif PROPERTIES
    IMPORTED_LOCATION "$out/lib/libavif.a"
    INTERFACE_INCLUDE_DIRECTORIES "$out/include"
    INTERFACE_LINK_LIBRARIES "${dav1d}/lib/libdav1d.a;${libyuv}/lib/libyuv.a"
  )
endif()
set(LIBAVIF_FOUND TRUE)
set(libavif_FOUND TRUE)
EOF
    '';
  }).overrideAttrs (old: {
    preConfigure = ''
      mkdir -p .pd-bin
      cat > .pd-bin/xcrun <<'EOF'
      #!/bin/sh
      [ "$1" = libtool ] || { echo "xcrun shim: only libtool" >&2; exit 1; }
      shift
      out= ins=
      while [ $# -gt 0 ]; do
        case "$1" in
          -static|-no_warning_for_no_symbols) ;;
          -o) shift; out="$1" ;;
          *) ins="$ins $1" ;;
        esac
        shift
      done
      tmp=$(mktemp -d)
      for a in $ins; do (cd "$tmp" && ${cross.ar} x "$a"); done
      rm -f "$out"
      ${cross.ar} rcs "$out" "$tmp"/*.o
      EOF
      chmod +x .pd-bin/xcrun
      export PATH="$PWD/.pd-bin:$PATH"
    '';
  });

  # icu 78.3 exact (ladybird pins 78.3; cross-build uses a native host pass for data tools)
  icu78 = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-icu";
    version = "78.3";
    src = fetchurl {
      url = "https://github.com/unicode-org/icu/releases/download/release-78.3/icu4c-78.3-sources.tgz";
      sha256 = "1h70pzx5ay9f49glmkwmx0p63jpyzvk0i0w78prh59sbc13plbis";
    };
    nativeBuildInputs = [ pkgs.python3 pkgs.pkg-config pkgs.gnumake ];
    configurePhase = ''
      runHook preConfigure
      mkdir -p host-build cross-build
      (
        cd host-build
        ../source/configure --prefix=$PWD/inst --disable-tests --disable-samples --disable-extras
        make -j$NIX_BUILD_CORES
      )
      (
        cd cross-build
        ${cross.autotoolsEnv}
        export LDFLAGS="${cross.ldflags} ${cross.cxxlibs}"
        ../source/configure \
          --host=${cross.targetTriple} \
          --with-cross-build=$PWD/../host-build \
          --prefix=$out \
          --enable-static --disable-shared \
          --disable-tests --disable-samples --disable-extras --disable-tools \
          --with-data-packaging=static
      )
      runHook postConfigure
    '';
    buildPhase = ''
      runHook preBuild
      make -C cross-build -j$NIX_BUILD_CORES
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      make -C cross-build install
      runHook postInstall
    '';
    dontFixup = true;
    inherit meta;
  };

  # libwebp 1.6.0 with mux and demux for animated webp
  libwebp = mkCMakeStatic {
    pname = "libwebp";
    version = "1.6.0";
    src = gh "webmproject" "libwebp" "v1.6.0" "0di1izy60bzlw43xdpggw6gnzd2mx1nn7m7g4cvyxbzgng155a4k";
    cmakeFlags = [
      "-DWEBP_BUILD_ANIM_UTILS=OFF" "-DWEBP_BUILD_CWEBP=OFF" "-DWEBP_BUILD_DWEBP=OFF"
      "-DWEBP_BUILD_GIF2WEBP=OFF" "-DWEBP_BUILD_IMG2WEBP=OFF" "-DWEBP_BUILD_VWEBP=OFF"
      "-DWEBP_BUILD_WEBPINFO=OFF" "-DWEBP_BUILD_WEBPMUX=OFF" "-DWEBP_BUILD_EXTRAS=OFF"
      "-DWEBP_BUILD_LIBWEBPMUX=ON" "-DWEBP_BUILD_LIBWEBPDEMUX=ON"
    ];
  };

  # harfbuzz 10.2.0 with coretext (macos path) and icu78
  harfbuzz = stdenv.mkDerivation {
    pname = "puredarwin-ladybird-harfbuzz";
    version = "10.2.0";
    src = fetchurl {
      url = "https://github.com/harfbuzz/harfbuzz/releases/download/10.2.0/harfbuzz-10.2.0.tar.xz";
      sha256 = "09w2nhjri585vrf5dcs063v0x1cv8rc6mi1jbmlahbpcz9l383k2";
    };
    nativeBuildInputs = [ pkgs.meson pkgs.ninja pkgs.pkg-config pkgs.python3 ];
    dontUseMesonConfigure = true;
    configurePhase = ''
      runHook preConfigure
      patchShebangs src
      export PKG_CONFIG_PATH="${icu78}/lib/pkgconfig"
      export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
      cat > cross.ini <<'EOF'
      ${cross.mesonCrossFile {
        extraCppArgs = [
          "-iframework" "${corefoundation}/System/Library/Frameworks"
          "-iframework" "${coregraphics}/System/Library/Frameworks"
          "-iframework" "${coretext}/System/Library/Frameworks"
          "-iframework" "${applicationservices}/System/Library/Frameworks"
        ];
        extraLinkArgs = [
          "-F${corefoundation}/System/Library/Frameworks"
          "-F${coregraphics}/System/Library/Frameworks"
          "-F${coretext}/System/Library/Frameworks"
          "-F${applicationservices}/System/Library/Frameworks"
        ];
      }}
      EOF
      meson setup build --cross-file cross.ini --prefix=$out --libdir=lib \
        --buildtype=release --default-library=static \
        -Dcoretext=enabled -Dicu=enabled -Dfreetype=disabled -Dglib=disabled \
        -Dgobject=disabled -Dcairo=disabled -Dchafa=disabled -Dtests=disabled \
        -Ddocs=disabled -Dutilities=disabled -Dintrospection=disabled
      runHook postConfigure
    '';
    buildPhase = "runHook preBuild; ninja -C build; runHook postBuild";
    installPhase = "runHook preInstall; ninja -C build install; runHook postInstall";
    dontFixup = true;
    inherit meta;
  };
}
