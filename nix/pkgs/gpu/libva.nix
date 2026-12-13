# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, meson
, ninja
, pkg-config
, darwinCrossToolchain
, nativeLd
, nativeMesonTools
, ldid
, libSystem
, appleSdk
, libdrm
, src
, version
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# VA-API DRM runtime (libva.2.dylib + libva-drm.2.dylib) for Mesa Gallium VA drivers (radeonsi, r600)
let
  targetInfo = import ../../lib/target-info.nix targetTriple;
in
stdenv.mkDerivation {
  pname = "puredarwin-libva";
  inherit version src;

  nativeBuildInputs = [ meson ninja pkg-config ];

  postPatch = ''
    # Mach-O does not support ELF .symver directives or --version-script
    : > va/va_compat.c
    substituteInPlace va/meson.build \
      --replace-quiet "'-Wl,--version-script,' + libva_sym_path" "" \
      --replace-quiet "libva_link_args = [ '-Wl,--version-script,' + libva_sym_path ]" "libva_link_args = []"
    # libva builds .so driver names on Linux; on Darwin dlopen loads .dylib
    substituteInPlace va/va.c \
      --replace-quiet "_drv_video.so" "_drv_video.dylib"
  '';

  configurePhase = ''
    runHook preConfigure
    export PKG_CONFIG_PATH="${libdrm}/lib/pkgconfig"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"

    cat > puredarwin-cross.ini <<EOF_INI
[binaries]
c = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
ar = '${darwinCrossToolchain}/bin/${targetTriple}-ar'
strip = '${darwinCrossToolchain}/bin/${targetTriple}-strip'
pkg-config = '${pkg-config}/bin/pkg-config'

[built-in options]
c_args = ['-isysroot', '${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk', '-mmacosx-version-min=26.5', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-fno-stack-protector', '-I${libSystem}/usr/include', '-I${libdrm}/include', '-I${libdrm}/include/libdrm']
c_link_args = ['-isysroot', '${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk', '-mmacosx-version-min=26.5', '-fuse-ld=${nativeLd}/bin/ld', '-nostdlib', '-L${libSystem}/usr/lib', '-L${libdrm}/lib', '-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib', '-Wl,-platform_version,macos,26.5,26.5', '-lSystem']

[host_machine]
system = 'darwin'
cpu_family = '${targetInfo.mesonCpuFamily}'
cpu = '${targetInfo.mesonCpu}'
endian = '${targetInfo.mesonEndian}'

[properties]
needs_exe_wrapper = true
EOF_INI

    meson setup build \
      --cross-file puredarwin-cross.ini \
      --prefix=/usr \
      --libdir=lib \
      --buildtype=release \
      -Ddisable_drm=false \
      -Dwith_x11=no \
      -Dwith_glx=no \
      -Dwith_wayland=no \
      -Dwith_win32=no \
      -Ddriverdir=/usr/lib/dri \
      -Denable_docs=false
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    DESTDIR=$out ninja -C build install

    INSTALL_NAME_TOOL="${nativeMesonTools}/bin/install_name_tool"
    for dylib in "$out"/usr/lib/*.dylib; do
      [ -f "$dylib" ] && [ ! -L "$dylib" ] || continue
      base=$(basename "$dylib")
      "$INSTALL_NAME_TOOL" -id "/usr/lib/$base" "$dylib" || true
      "$INSTALL_NAME_TOOL" -change "@rpath/libva.2.dylib" "/usr/lib/libva.2.dylib" "$dylib" 2>/dev/null || true
      "$INSTALL_NAME_TOOL" -change "@rpath/libdrm.2.dylib" "/lib/libdrm.2.dylib" "$dylib" 2>/dev/null || true
      ${ldid}/bin/ldid -S "$dylib"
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
    description = "VA-API DRM runtime for PureDarwin hardware video decode";
    license = licenses.mit;
    platforms = platforms.unix;
  };
}
