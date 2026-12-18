# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, pkg-config
, nasm
, gnumake
, perl
, darwinCrossToolchain
, nativeLd
, nativeMesonTools
, ldid
, libSystem
, appleSdk
, zlib
, libiconv
, libdrm
, libva
, sdl2
, vulkanHeaders
, corefoundation
, foundation
, libobjc
, openglFramework
, mesa
, coregraphics
, corevideo
, coreservices
, quartzcore
, appFrameworks
, src
, version
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# FFmpeg (LGPL-2.1-or-later) with VideoToolbox, VA-API, and Vulkan hardware video decode
let
  targetInfo = import ../../lib/target-info.nix targetTriple;
  ffArch = if targetInfo.arch == "arm64" then "aarch64" else targetInfo.arch;
  fwDirs = [
    # the AppKit-free half: VideoToolbox, CoreMedia and the rest FFmpeg links
    "${appFrameworks.core or appFrameworks}/System/Library/Frameworks"
    "${corevideo}/System/Library/Frameworks"
    "${coregraphics}/System/Library/Frameworks"
    "${quartzcore}/System/Library/Frameworks"
    "${coreservices}/System/Library/Frameworks"
    "${corefoundation}/System/Library/Frameworks"
    "${foundation}/System/Library/Frameworks"
    "${openglFramework}/System/Library/Frameworks"
  ];
  fwFlags = lib.concatMapStringsSep " " (d: "-F${d}") fwDirs;
in
stdenv.mkDerivation {
  pname = "puredarwin-ffmpeg";
  inherit version src;

  nativeBuildInputs = [ pkg-config nasm gnumake perl ];

  configurePhase = ''
    runHook preConfigure

    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export PKG_CONFIG_PATH="${sdl2}/usr/lib/pkgconfig:${libva}/usr/lib/pkgconfig:${libdrm}/lib/pkgconfig:${zlib}/lib/pkgconfig"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"

    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    NM="${darwinCrossToolchain}/bin/${targetTriple}-nm"
    STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"

    EXTRA_CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include -I${corefoundation}/include -I${foundation}/usr/include -I${libobjc}/usr/include -I${mesa}/usr/include -I${coregraphics}/usr/include -I${corevideo}/usr/include -I${coreservices}/usr/include -I${quartzcore}/usr/include -I${zlib}/include -I${libiconv}/usr/include -I${sdl2}/usr/include/SDL2 -I${libva}/usr/include -I${libdrm}/include -I${libdrm}/include/libdrm -I${vulkanHeaders}/include ${fwFlags}"
    EXTRA_LDFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${libobjc}/usr/lib -L${coregraphics}/usr/lib -L${corevideo}/usr/lib -L${coreservices}/usr/lib -L${quartzcore}/usr/lib -L${zlib}/lib -L${libiconv}/usr/lib -L${sdl2}/usr/lib -L${libva}/usr/lib -L${libdrm}/lib ${fwFlags} -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    ./configure       --enable-cross-compile       --target-os=darwin       --arch=${ffArch}       --cc="$CC"       --cxx="$CC" --objcc="$CC"       --ar="$AR"       --ranlib="$RANLIB"       --nm="$NM"       --strip="$STRIP"       --pkg-config="${pkg-config}/bin/pkg-config"       --prefix=/usr       --libdir=/usr/lib       --shlibdir=/usr/lib       --incdir=/usr/include       --extra-cflags="$EXTRA_CFLAGS" --extra-cxxflags="$EXTRA_CFLAGS" --extra-objcflags="$EXTRA_CFLAGS"       --extra-ldflags="$EXTRA_LDFLAGS"       --enable-shared       --disable-static       --enable-pic       --disable-debug       --disable-stripping       --disable-doc       --disable-avdevice       --disable-indevs       --disable-outdevs       --disable-audiotoolbox       --disable-avfoundation       --disable-appkit       --disable-coreimage       --disable-metal       --disable-securetransport       --enable-sdl2 --enable-ffplay       --disable-bzlib       --disable-lzma       --enable-zlib       --enable-iconv       --enable-videotoolbox       --disable-encoder=h264_videotoolbox,hevc_videotoolbox,prores_videotoolbox       --enable-vaapi       --enable-vulkan --disable-libxcb --disable-xlib --disable-vdpau --disable-sndio --disable-alsa || { grep -E "error:|ERROR:|check_apple_framework|VTDecompression" ffbuild/config.log | tail -n 80; exit 1; }

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make DESTDIR=$out install

    INT="${nativeMesonTools}/bin/install_name_tool"
    for f in "$out"/usr/lib/*.dylib "$out"/usr/bin/ffmpeg "$out"/usr/bin/ffprobe "$out"/usr/bin/ffplay; do
      [ -f "$f" ] && [ ! -L "$f" ] || continue
      "$INT" -change "@rpath/libSDL2-2.0.0.dylib" "/usr/lib/libSDL2-2.0.0.dylib" "$f" 2>/dev/null || true
      "$INT" -change "@rpath/libva.2.dylib" "/usr/lib/libva.2.dylib" "$f" 2>/dev/null || true
      "$INT" -change "@rpath/libva-drm.2.dylib" "/usr/lib/libva-drm.2.dylib" "$f" 2>/dev/null || true
      "$INT" -change "@rpath/libdrm.2.dylib" "/lib/libdrm.2.dylib" "$f" 2>/dev/null || true
      ${ldid}/bin/ldid -S "$f"
    done

    for pc in "$out"/usr/lib/pkgconfig/*.pc; do
      [ -f "$pc" ] || continue
      substituteInPlace "$pc" --replace-fail "prefix=/usr" "prefix=$out/usr"
    done
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "FFmpeg multimedia framework with hardware video decode for PureDarwin";
    license = licenses.lgpl21Plus;
    platforms = platforms.unix;
  };
}
