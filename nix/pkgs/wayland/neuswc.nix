# SPDX-License-Identifier: MIT

{ stdenv
, lib
, meson
, ninja
, pkg-config
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, pdwmSource
, fontconfig
, freetype
, iokit
, neuwld
, mesaNox
, pdsurface
, pdVirglShim ? null
, pixman
, wayland
, waylandProtocols
, waylandScanner
, xkbcommon
  # the drm video backend on /dev/dri/card0 instead of an IOFramebuffer, neuwld then has its libdrm backend
, libdrm ? null
  # the server for X11 programs, and the static xcb libraries its window manager links. Without it there are none
, xwayland ? null
, libxcb ? null
, libXau ? null
, libXdmcp ? null
, src
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  targetInfo = import ../../lib/target-info.nix targetTriple;
  wldLibdrm = neuwld.libdrm or null;
  drmDeps = lib.unique (lib.optional (libdrm != null) libdrm
    ++ lib.optional (wldLibdrm != null) wldLibdrm);
  deps = [ fontconfig freetype neuwld mesaNox pixman wayland waylandProtocols xkbcommon ]
    ++ drmDeps
    ++ lib.optional (pdVirglShim != null) pdVirglShim;
  withXwayland = xwayland != null;
  xcbDeps = lib.optionals withXwayland [ libxcb libXau libXdmcp ];
in
assert withXwayland -> libxcb != null && libXau != null && libXdmcp != null;
stdenv.mkDerivation {
  pname = "puredarwin-neuswc";
  version = "0-unstable-2026-09-04";
  inherit src;

  nativeBuildInputs = [ meson ninja pkg-config waylandScanner ];
  buildInputs = deps ++ lib.optional withXwayland xwayland ++ xcbDeps;

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${waylandScanner}/bin:$PATH"
    export PKG_CONFIG_PATH="${fontconfig}/lib/pkgconfig:${freetype}/lib/pkgconfig:${neuwld}/lib/pkgconfig:${mesaNox}/usr/lib/pkgconfig:${pdsurface}/usr/lib/pkgconfig:${pixman}/lib/pkgconfig:${wayland}/lib/pkgconfig:${waylandProtocols}/share/pkgconfig:${xkbcommon}/lib/pkgconfig${lib.concatMapStrings (dependency: ":${dependency}/lib/pkgconfig") drmDeps}${lib.concatMapStrings (dependency: ":${dependency}/lib/pkgconfig") xcbDeps}${lib.optionalString withXwayland ":${xwayland}/lib/pkgconfig:${xwayland}/usr/lib/pkgconfig"}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"

    cat > puredarwin-cross.ini <<EOF
[binaries]
c = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
ar = '${darwinCrossToolchain}/bin/${targetTriple}-ar'
strip = '${darwinCrossToolchain}/bin/${targetTriple}-strip'
pkg-config = '${pkg-config}/bin/pkg-config'

[built-in options]
c_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-D_DARWIN_C_SOURCE', '-D__PUREDARWIN__=1', '-fno-stack-protector', '-I${libSystem}/usr/include'${lib.optionalString (pdVirglShim != null) ", '-I${pdVirglShim}/include'${lib.optionalString (libdrm == null) ", '-DPD_VIRTIO_CURSOR=1'"}"}]
c_link_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-fuse-ld=${nativeLd}/bin/ld', '-nostdlib', '-L${libSystem}/usr/lib', '-L${corefoundation}/usr/lib', '-F${iokit}/System/Library/Frameworks', '-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib', '-Wl,-dylib_file,/usr/lib/libCoreFoundation.dylib:${corefoundation}/usr/lib/libCoreFoundation.dylib', '-Wl,-platform_version,macos,26.5,26.5', '-Wl,-framework,IOKit'${lib.optionalString (pdVirglShim != null) ", '-L${pdVirglShim}/usr/lib', '-lpd_virgl_shim'"}${lib.optionalString withXwayland ", '-L${libXau}/lib', '-L${libXdmcp}/lib', '-lXau', '-lXdmcp'"}, '-lCoreFoundation', '-lSystem']

[host_machine]
system = 'darwin'
subsystem = 'macos'
cpu_family = '${targetInfo.mesonCpuFamily}'
cpu = '${targetInfo.mesonCpu}'
endian = '${targetInfo.mesonEndian}'

[properties]
needs_exe_wrapper = true
EOF

    # Our own swc manager, built with the same libswc flags as the vendored
    # example; grafted here to leave the vendored tree untouched.
    mkdir -p pdwm
    cp ${pdwmSource} pdwm/pdwm.c
    cat > pdwm/meson.build <<'EOF'
executable('pdwm', 'pdwm.c', dependencies: libswc)
EOF
    echo "subdir('pdwm')" >> meson.build

    meson setup build \
      --cross-file puredarwin-cross.ini \
      --prefix=$out \
      --libdir=lib \
      --buildtype=release \
      -Ddefault_library=static \
      -Dauto_features=disabled \
      ${if libdrm != null then "-Dvideo=drm" else "-Dvideo=fb -Dfb=darwin"} \
      -Dinput=darwin \
      -Dxwayland=${if withXwayland then "enabled" else "disabled"} \
      -Dudev=disabled \
      -Dextra=true \
      -Dexample=true
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    ninja -C build install
    # Ship pdwm, not the vendored example, which force-tiles windows and
    # binds Super+Q to quit the session.
    install -m755 build/pdwm/pdwm $out/bin/neuswc
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "Simple Wayland compositor library for Darwin";
    license = licenses.mit;
    platforms = platforms.unix;
  };
}
