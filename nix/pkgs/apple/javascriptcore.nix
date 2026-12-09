# javascriptcore.nix - JavaScriptCore.framework, the script engine C interface over the vendored QuickJS engine
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, appleSdk
, libSystem
, corefoundation
, src
, quickjsSrc
, targetTriple ? "x86_64-apple-darwin20.4"
}:

stdenv.mkDerivation {
  pname = "puredarwin-javascriptcore";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    mkdir -p cf-headers
    ln -s ${corefoundation}/include cf-headers/CoreFoundation
    CFLAGS="-isysroot $SDK -mmacosx-version-min=26.5 -O2 -fvisibility=hidden -D_DARWIN_C_SOURCE -DNDEBUG \
      -Icf-headers -I${libSystem}/usr/include -I${src} -I${quickjsSrc}"
    # the engine as upstream ships it, its symbols kept private to the framework
    # the version is read at build time, reading it at eval time needs the source built first
    QJS_VERSION=$(tr -d '\n' < ${quickjsSrc}/VERSION)
    for f in quickjs cutils dtoa libregexp libunicode; do
      $CC $CFLAGS -w -DCONFIG_VERSION="\"$QJS_VERSION\"" -c ${quickjsSrc}/$f.c -o $f.o
    done
    $CC $CFLAGS -Wall -c ${src}/JSCore.c -o JSCore.o
    $CC -isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -dynamiclib \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 -compatibility_version 1 -current_version 1 \
      -install_name /System/Library/Frameworks/JavaScriptCore.framework/Versions/A/JavaScriptCore \
      JSCore.o quickjs.o cutils.o dtoa.o libregexp.o libunicode.o -lCoreFoundation -lSystem -o JavaScriptCore
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    fw=$out/System/Library/Frameworks/JavaScriptCore.framework
    mkdir -p $fw/Versions/A/Headers $fw/Versions/A/Resources
    install -m755 JavaScriptCore $fw/Versions/A/JavaScriptCore
    cp ${src}/*.h $fw/Versions/A/Headers/
    cp ${quickjsSrc}/LICENSE $fw/Versions/A/Resources/QuickJS-LICENSE
    ln -s A $fw/Versions/Current
    ln -s Versions/Current/JavaScriptCore $fw/JavaScriptCore
    ln -s Versions/Current/Headers $fw/Headers
    ln -s Versions/Current/Resources $fw/Resources
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    license = [ lib.licenses.mpl20 lib.licenses.bsd2 lib.licenses.mit ];
    description = "The script engine C interface, over QuickJS";
    platforms = lib.platforms.unix;
  };
}
