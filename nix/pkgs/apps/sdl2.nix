# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, cmake
, ninja
, pkg-config
, waylandScanner
, darwinCrossToolchain
, nativeLd
, nativeMesonTools
, ldid
, libSystem
, appleSdk
, wayland
, waylandProtocols
, xkbcommon
, mesa
, corefoundation
, foundation
, libobjc
, audiotoolbox
, appFrameworks
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# sdl2 with wayland, egl/gles2, and coreaudio
let
  targetInfo = import ../../lib/target-info.nix targetTriple;
  fwDirs = [
    "${audiotoolbox}/System/Library/Frameworks"
    # the AppKit-free half: SDL2 here has no Cocoa video
    "${appFrameworks.core or appFrameworks}/System/Library/Frameworks"
    "${corefoundation}/System/Library/Frameworks"
    "${foundation}/System/Library/Frameworks"
  ];
  fwFlags = lib.concatMapStringsSep " " (d: "-F${d}") fwDirs;
in
stdenv.mkDerivation {
  pname = "puredarwin-sdl2";
  version = "2.32.6";

  src = fetchFromGitHub {
    owner = "libsdl-org";
    repo = "SDL";
    rev = "release-2.32.6";
    sha256 = "0v0qp8lwg5pggkzqj4qs9lcwasrwrr3n9wwhf5626i635gx5cydi";
  };

  nativeBuildInputs = [ cmake ninja pkg-config waylandScanner ];

  postPatch = ''
    # enable wayland and egl/gles2 on darwin
    substituteInPlace CMakeLists.txt \
      --replace-fail "CheckCOCOA()" "CheckCOCOA()
      CheckEGL()
      CheckOpenGLES()
      CheckWayland()
      list(APPEND SOURCE_FILES src/core/unix/SDL_poll.c)" \
      --replace-quiet "set(SDL_FRAMEWORK_CARBON 1)" "" \
      --replace-quiet "set(SDL_FRAMEWORK_COCOA 1)" "" \
      --replace-quiet "set(SDL_FRAMEWORK_COREVIDEO 1)" ""
    # use darwin dylib names and 64-bit wayland display pointer for egl
    substituteInPlace src/video/SDL_egl.c \
      --replace-fail "#elif defined(SDL_VIDEO_DRIVER_COCOA)" "#elif defined(SDL_VIDEO_DRIVER_COCOA) || defined(__APPLE__)" \
      --replace-fail "\"libEGL.dylib\"" "\"/usr/lib/libEGL.1.dylib\"" \
      --replace-fail "\"libGLESv2.dylib\"" "\"/usr/lib/libGLESv2.2.dylib\"" \
      --replace-fail "int SDL_EGL_LoadLibrary(_THIS, const char *egl_path, NativeDisplayType native_display, EGLenum platform)" "int SDL_EGL_LoadLibrary(_THIS, const char *egl_path, uintptr_t native_display, EGLenum platform)" \
      --replace-fail "_this->egl_data->eglGetDisplay(native_display)" "_this->egl_data->eglGetDisplay((NativeDisplayType)native_display)"
    substituteInPlace src/video/SDL_egl_c.h \
      --replace-fail "extern int SDL_EGL_LoadLibrary(_THIS, const char *path, NativeDisplayType native_display, EGLenum platform);" "extern int SDL_EGL_LoadLibrary(_THIS, const char *path, uintptr_t native_display, EGLenum platform);"
    substituteInPlace src/video/wayland/SDL_waylandopengles.c \
      --replace-fail "(NativeDisplayType) data->display, 0" "(uintptr_t) data->display, 0x31D8 /* EGL_PLATFORM_WAYLAND_EXT */"
    # darwin lacks pipe2 and sigtimedwait
    substituteInPlace src/video/wayland/SDL_waylanddatamanager.c \
      --replace-fail "#include <signal.h>" "#include <signal.h>
#ifdef __APPLE__
static int pd_pipe2(int fd[2], int flags) {
    if (pipe(fd) != 0) return -1;
    if (flags & O_CLOEXEC) { fcntl(fd[0], F_SETFD, FD_CLOEXEC); fcntl(fd[1], F_SETFD, FD_CLOEXEC); }
    if (flags & O_NONBLOCK) { fcntl(fd[0], F_SETFL, O_NONBLOCK); fcntl(fd[1], F_SETFL, O_NONBLOCK); }
    return 0;
}
#define pipe2 pd_pipe2
#define sigtimedwait(set, info, ts) (-1)
#endif"
  '';

  configurePhase = ''
    runHook preConfigure

    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:${waylandScanner}/bin:$PATH"
    export PKG_CONFIG_PATH="${wayland}/lib/pkgconfig:${waylandProtocols}/share/pkgconfig:${xkbcommon}/lib/pkgconfig:${mesa}/lib/pkgconfig:${mesa}/usr/lib/pkgconfig"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"

    CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include -I${corefoundation}/include -I${foundation}/usr/include -I${libobjc}/usr/include -I${audiotoolbox}/usr/include -I${wayland}/include -I${xkbcommon}/include -I${mesa}/usr/include -I${mesa}/include ${fwFlags}"
    LDFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -L${foundation}/usr/lib -L${libobjc}/usr/lib -L${audiotoolbox}/usr/lib -L${wayland}/lib -L${xkbcommon}/lib -L${mesa}/usr/lib -L${mesa}/lib ${fwFlags} -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-platform_version,macos,26.5,26.5 -framework CoreFoundation -lSystem -lobjc"

    cmake -S . -B build -G Ninja \
      -DCMAKE_SYSTEM_NAME=Darwin \
      -DCMAKE_SYSTEM_PROCESSOR=${targetInfo.arch} \
      -DCMAKE_C_COMPILER="${darwinCrossToolchain}/bin/${targetTriple}-clang" \
      -DCMAKE_OBJC_COMPILER="${darwinCrossToolchain}/bin/${targetTriple}-clang" \
      -DCMAKE_AR="${darwinCrossToolchain}/bin/${targetTriple}-ar" \
      -DCMAKE_RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib" \
      -DCMAKE_INSTALL_PREFIX=/usr \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DCMAKE_INSTALL_NAME_DIR=/usr/lib \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_FLAGS="$CFLAGS" \
      -DCMAKE_OBJC_FLAGS="$CFLAGS" \
      -DCMAKE_SHARED_LINKER_FLAGS="$LDFLAGS" \
      -DCMAKE_EXE_LINKER_FLAGS="$LDFLAGS" \
      -DSDL_SHARED=ON \
      -DSDL_STATIC=OFF \
      -DSDL_TEST=OFF \
      -DSDL_COCOA=OFF \
      -DSDL_X11=OFF \
      -DSDL_METAL=OFF \
      -DSDL_RENDER_METAL=OFF \
      -DSDL_OPENGL=OFF \
      -DSDL_OPENGLES=ON \
      -DSDL_WAYLAND=ON \
      -DSDL_WAYLAND_SHARED=OFF \
      -DSDL_WAYLAND_LIBDECOR=OFF \
      -DSDL_WAYLAND_QT_TOUCH=OFF \
      -DSDL_VULKAN=OFF \
      -DSDL_COREAUDIO=ON \
      -DSDL_JOYSTICK=OFF \
      -DSDL_HAPTIC=OFF \
      -DSDL_SENSOR=OFF \
      -DSDL_HIDAPI=OFF \
      -DSDL_POWER=OFF \
      -DSDL_DBUS=OFF \
      -DSDL_IBUS=OFF \
      -DSDL_MISC=OFF \
      -DSDL_LOCALE=OFF \
      -DSDL_FILESYSTEM=OFF \
      -DWAYLAND_SCANNER="${waylandScanner}/bin/wayland-scanner"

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

    INT="${nativeMesonTools}/bin/install_name_tool"
    for dylib in "$out"/usr/lib/*.dylib; do
      [ -f "$dylib" ] && [ ! -L "$dylib" ] || continue
      "$INT" -change "@rpath/libwayland-client.0.dylib" "/usr/lib/libwayland-client.0.dylib" "$dylib" 2>/dev/null || true
      "$INT" -change "@rpath/libwayland-egl.1.dylib" "/usr/lib/libwayland-egl.1.dylib" "$dylib" 2>/dev/null || true
      "$INT" -change "@rpath/libwayland-cursor.0.dylib" "/usr/lib/libwayland-cursor.0.dylib" "$dylib" 2>/dev/null || true
      "$INT" -change "@rpath/libxkbcommon.0.dylib" "/usr/lib/libxkbcommon.0.dylib" "$dylib" 2>/dev/null || true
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
    description = "Simple DirectMedia Layer 2 (Wayland + CoreAudio) for PureDarwin";
    license = licenses.zlib;
    platforms = platforms.unix;
  };
}
