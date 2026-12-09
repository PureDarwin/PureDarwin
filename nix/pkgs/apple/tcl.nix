# tcl.nix - Tcl.framework at the 8.5 path Mac apps link against, built from the Tcl 8.6 source
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchurl
, darwinCrossToolchain
, nativeLd
, libSystem
, libzDylib
, appleSdk
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# The 8.6 C API is a superset of 8.5's, and apps record the 8.5 install name and compatibility version. The library scripts
# (init.tcl and the encodings) live in /usr/lib/tcl8.6, where Tcl_Init looks for them. Tcl is under its own BSD-style licence, see license.terms
stdenv.mkDerivation rec {
  pname = "puredarwin-tcl";
  version = "8.6.16";

  src = fetchurl {
    url = "https://downloads.sourceforge.net/sourceforge/tcl/tcl${version}-src.tar.gz";
    hash = "sha256-kcuPphdxxjwmLvtVMFm3x61nV6+lhXr2Jl5LC9wqFKU=";
  };

  sourceRoot = "tcl${version}/unix";

  configurePhase = ''
    runHook preConfigure

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export CPPFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -fPIC -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    ./configure \
      --host=${targetTriple} \
      --build=x86_64-pc-linux-gnu \
      --prefix=/usr \
      --disable-shared \
      --disable-threads \
      --disable-load \
      --disable-symbols

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES libtcl8.6.a

    ${darwinCrossToolchain}/bin/${targetTriple}-clang -dynamiclib \
      -isysroot "$DARWIN_SDK_ROOT" \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${libzDylib}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -install_name /System/Library/Frameworks/Tcl.framework/Versions/8.5/Tcl \
      -compatibility_version 8.5.0 -current_version 8.5.9 \
      -Wl,-force_load,libtcl8.6.a \
      -lz -lSystem \
      -o Tcl
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    fw=$out/System/Library/Frameworks/Tcl.framework
    mkdir -p $fw/Versions/8.5/Resources
    cp Tcl $fw/Versions/8.5/Tcl
    ln -sfn 8.5 $fw/Versions/Current
    ln -sfn Versions/Current/Tcl $fw/Tcl
    ln -sfn Versions/Current/Resources $fw/Resources
    make install-libraries DESTDIR=$out INSTALL_ROOT=$out
    mkdir -p $out/usr/include
    cp ../generic/tcl.h ../generic/tclDecls.h ../generic/tclPlatDecls.h $out/usr/include/
    mkdir -p $out/usr/share/licenses/tcl
    cp ../license.terms $out/usr/share/licenses/tcl/
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Tcl built as Tcl.framework for apps linked against the macOS one";
    license = licenses.tcltk;
    platforms = platforms.unix;
  };
}
