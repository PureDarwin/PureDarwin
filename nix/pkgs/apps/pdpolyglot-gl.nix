# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# libGL and libGLU for arm64 programs under PDPolyglot. They export Mesa's names and draw nothing, until OpenGL
# calls go to the native driver. In Mesa's layout, so arm64 packages can link it in place of an arm64 Mesa.
{ stdenv
, lib
, nativeLd
, appleSdk
, arm64CrossToolchain
, arm64LibSystem
  # Mesa's headers and the stubs of its libraries
, mesaHeaders
}:

stdenv.mkDerivation {
  pname = "puredarwin-pdpolyglot-gl";
  version = "0.1";

  src = ../../../src/Userspace/Compat/pdpolyglot/guest;

  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc="${arm64CrossToolchain}/bin/arm64-apple-darwin20.4-clang -isysroot $SDK -mmacosx-version-min=26.5 -Qunused-arguments"
    for l in libGL libGLU; do
      sh gl-stand-in.sh ${mesaHeaders}/usr/lib/$l.1.tbd > $l.s
      $cc -c -o $l.o $l.s
      $cc -fuse-ld=${nativeLd}/bin/ld -nostdlib -dynamiclib -install_name /usr/lib/$l.1.dylib -o $l.1.dylib $l.o \
        -L${arm64LibSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${arm64LibSystem}/usr/lib/system/libdyld.dylib -lSystem
    done
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 -t $out/usr/lib libGL.1.dylib libGLU.1.dylib
    ln -s libGL.1.dylib $out/usr/lib/libGL.dylib
    ln -s libGLU.1.dylib $out/usr/lib/libGLU.dylib
    cp -r ${mesaHeaders}/usr/include $out/usr/include
    runHook postInstall
  '';

  meta = with lib; {
    description = "Stand-in libGL and libGLU for arm64 programs under PDPolyglot";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
