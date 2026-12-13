# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, meson
, ninja
, pkg-config
, python3
, darwinCrossToolchain
, nativeLd
, libSystem
, corefoundation
, iokit
, puredarwinSource
, src
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
# the amdgpu library and /dev/dri device lookup, for mesa's radeonsi and radv
, amdgpu ? false
# libdrm_nouveau for mesa's nouveau driver, built with the amdgpu library
, nouveau ? false
# libdrm_radeon for mesa's r600 and radeonsi drivers (PDDRMradeon / pre-GCN UVD)
, radeon ? false
}:

let
  targetInfo = import ../../lib/target-info.nix targetTriple;
in
stdenv.mkDerivation {
  pname = if amdgpu then "puredarwin-libdrm-amdgpu" else "puredarwin-libdrm";
  version = "2.4.133";
  inherit src;

  nativeBuildInputs = [ meson ninja pkg-config python3 ];

  patches = lib.optional amdgpu "${puredarwinSource}/puredarwin-dri.patch";

  postPatch = ''
    mkdir -p compat/sys
    cat > compat/sys/sysmacros.h <<EOF
#ifndef PUREDARWIN_SYSMACROS_H
#define PUREDARWIN_SYSMACROS_H
#include <sys/types.h>
#ifndef major
#define major(dev) ((int)(((dev) >> 24) & 0xff))
#endif
#ifndef minor
#define minor(dev) ((int)((dev) & 0xffffff))
#endif
#ifndef makedev
#define makedev(major, minor) ((dev_t)((((dev_t)(major)) << 24) | ((dev_t)(minor) & 0xffffff)))
#endif
#endif
EOF
    substituteInPlace meson.build \
      --replace "['windows', 'darwin']" "['windows']"
    cp ${puredarwinSource}/xf86drmPuredarwin.c .
    cp ${puredarwinSource}/xf86drmPuredarwin.h .
    substituteInPlace meson.build \
      --replace "'xf86drmMode.c'" "'xf86drmMode.c', 'xf86drmPuredarwin.c'" \
      --replace "install_headers('libsync.h', 'xf86drm.h', 'xf86drmMode.h')" \
                "install_headers('libsync.h', 'xf86drm.h', 'xf86drmMode.h', 'xf86drmPuredarwin.h')"
  '';

  configurePhase = ''
    runHook preConfigure
    cat > puredarwin-cross.ini <<EOF
[binaries]
c = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
ar = '${darwinCrossToolchain}/bin/${targetTriple}-ar'
strip = '${darwinCrossToolchain}/bin/${targetTriple}-strip'
pkg-config = '${pkg-config}/bin/pkg-config'

[built-in options]
c_args = ['-isysroot', '${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk', '-mmacosx-version-min=26.5', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-fno-stack-protector', '-I${libSystem}/usr/include', '-I$PWD/compat']
c_link_args = ['-isysroot', '${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk', '-mmacosx-version-min=26.5', '-F${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/System/Library/Frameworks', '-fuse-ld=${nativeLd}/bin/ld', '-nostdlib', '-L${libSystem}/usr/lib', '-L${corefoundation}/usr/lib', '-F${iokit}/System/Library/Frameworks', '-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib', '-Wl,-platform_version,macos,26.5,26.5', '-framework', 'IOKit', '-lCoreFoundation', '-lSystem']

[host_machine]
system = 'darwin'
cpu_family = '${targetInfo.mesonCpuFamily}'
cpu = '${targetInfo.mesonCpu}'
endian = '${targetInfo.mesonEndian}'

[properties]
needs_exe_wrapper = true
EOF
    meson setup build \
      --cross-file puredarwin-cross.ini \
      --prefix=/ \
      --libdir=lib \
      --buildtype=release \
      -Ddefault_library=both \
      -Damdgpu=${if amdgpu then "enabled" else "disabled"} \
      -Dintel=disabled \
      -Dnouveau=${if nouveau then "enabled" else "disabled"} \
      -Dradeon=${if radeon then "enabled" else "disabled"} \
      -Dvmwgfx=disabled \
      -Dtests=false \
      -Dman-pages=disabled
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
    # The image flattens this package under /, but dependent cross-builds
    # consume the pkg-config file from the Nix store first.
  '' + (if amdgpu then ''
    for pc in $out/lib/pkgconfig/*.pc; do
      substituteInPlace "$pc" --replace-fail 'prefix=/' "prefix=$out"
    done
  '' else ''
    substituteInPlace $out/lib/pkgconfig/libdrm.pc \
      --replace-fail 'prefix=/' "prefix=$out"
  '') + ''
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "PureDarwin userspace DRM ABI and format definitions";
    license = licenses.mit;
    platforms = platforms.unix;
  };
}
