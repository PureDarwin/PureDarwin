# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
, libSystem
, mesa
, glu
  # Mesa's headers and link stubs, with them a change to Mesa does not rebuild this
, mesaHeaders ? null
, libX11 ? null
, xorgproto ? null
, libXext ? null
, libxcb ? null
, libXau ? null
, libXdmcp ? null
, src
  # CGL is offscreen-only, so the EGL backend uses Mesa's surfaceless platform
  # and needs no window system at all. The GLX backend needs an X server.
, withX11 ? true
, appleSdk
}:

let

  installName = "/System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL";
in
stdenv.mkDerivation {
  pname = "puredarwin-opengl-framework${lib.optionalString (!withX11) "-nox"}";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild

    mkdir -p sdk link
    ${lib.optionalString (mesaHeaders != null) ''
      ln -s ${mesaHeaders}/usr/lib/libGL.1.tbd link/libGL.tbd
      ln -s ${mesaHeaders}/usr/lib/libGLU.1.tbd link/libGLU.tbd
      tar -xf ${glu.src} --strip-components=1 --wildcards '*/include/GL/glu.h'
    ''}
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -I${src}/include -I${if mesaHeaders != null then mesaHeaders else mesa}/usr/include \
      ${lib.optionalString withX11 "-I${libX11}/include -I${xorgproto}/include"} \
      ${lib.optionalString (!withX11) "-DPD_CGL_USE_EGL=1"} \
      -I${libSystem}/usr/include \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib ${if mesaHeaders != null then "-Llink" else "-L${mesa}/usr/lib -L${glu}/usr/lib"} \
      ${lib.optionalString withX11 "-L${libX11}/lib -L${libXext}/lib -L${libxcb}/lib -L${libXau}/lib -L${libXdmcp}/lib"} \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,${installName} \
      -compatibility_version 1 -current_version 1 \
      -Wl,-reexport-lGL \
      -Wl,-reexport-lGLU \
      ${lib.optionalString withX11 "-lX11 -lXext -lxcb -lXau -lXdmcp"} \
      -lSystem \
      ${src}/CGL.c ${src}/GLImaging.c ${src}/GLNames.S ${src}/GLITable.c ${src}/GLITable.S \
      -o OpenGL

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    frameworkDir="$out/System/Library/Frameworks/OpenGL.framework"
    mkdir -p "$frameworkDir/Versions/A/Headers"
    cp OpenGL "$frameworkDir/Versions/A/OpenGL"
    cp -a ${src}/include/OpenGL/. "$frameworkDir/Versions/A/Headers/"
    # cp -a carried the store's read-only mode onto Headers/.
    chmod u+w "$frameworkDir/Versions/A/Headers"
    # Real OpenGL.framework ships glu.h too, and ports include <OpenGL/glu.h>.
    # Mesa's copy includes <GL/gl.h> rather than <OpenGL/gl.h>; every consumer
    # here already has Mesa's include dir on the search path.
    cp ${if mesaHeaders != null then "include/GL/glu.h" else "${glu}/usr/include/GL/glu.h"} "$frameworkDir/Versions/A/Headers/glu.h"

    # GLFW and others find the framework by identifier, then look GL entry points up in it
    mkdir -p "$frameworkDir/Versions/A/Resources"
    cat > "$frameworkDir/Versions/A/Resources/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>OpenGL</string>
	<key>CFBundleIdentifier</key>
	<string>com.apple.opengl</string>
	<key>CFBundleName</key>
	<string>OpenGL</string>
	<key>CFBundlePackageType</key>
	<string>FMWK</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0</string>
</dict>
</plist>
PLIST

    ln -s A "$frameworkDir/Versions/Current"
    ln -s Versions/Current/OpenGL "$frameworkDir/OpenGL"
    ln -s Versions/Current/Headers "$frameworkDir/Headers"
    ln -s Versions/Current/Resources "$frameworkDir/Resources"

    # libGL and libGLU where macOS keeps them, SDL opens Libraries/libGL.dylib and Wine links Libraries/libGLU.dylib
    mkdir -p "$frameworkDir/Versions/A/Libraries"
    ln -s ../OpenGL "$frameworkDir/Versions/A/Libraries/libGL.dylib"
    ln -s /usr/lib/libGLU.1.dylib "$frameworkDir/Versions/A/Libraries/libGLU.dylib"
    # The system tree can merge multiple providers into Libraries. Use
    # per-library links so the merged directory retains these entry points.
    mkdir -p "$frameworkDir/Libraries"
    ln -s ../Versions/A/Libraries/libGL.dylib "$frameworkDir/Libraries/libGL.dylib"
    ln -s ../Versions/A/Libraries/libGLU.dylib "$frameworkDir/Libraries/libGLU.dylib"

    # Flat dylib alias under /usr/lib, as Security.framework does, for callers
    # that link -lOpenGL instead of -framework OpenGL.
    mkdir -p "$out/usr/lib"
    ln -s "../../System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL" \
      "$out/usr/lib/libOpenGL.dylib"

    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    license = [ licenses.mpl20 licenses.bsd2 ];
    description = "PureDarwin OpenGL.framework: CGL over GLX pbuffers, re-exporting the GL and GLU APIs";
    platforms = platforms.unix;
  };
}
