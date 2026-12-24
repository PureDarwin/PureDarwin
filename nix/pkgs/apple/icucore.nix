# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, ldid
, libSystem
,  # armv6 is 32-bit: no chained fixups, and -mmacosx-version-min does not
   # apply to a plain darwin triple.
  isArmv6 ? lib.hasPrefix "armv6-" targetTriple
, compilerRt ? null
, libcxxabiDylib
  # icu is c++ linked with -nostdlib, so libc++ (reexporting libc++abi) goes on the line itself
, libcxxDylib
, icuSrc
, appleSdk
}:

let
  # ICU links its dylibs under build names and gets /usr/lib ids after, ld64 only adds the
  # shared cache's split segment info by itself for a /usr/lib install name
  splitSeg = lib.optionalString (lib.hasPrefix "x86_64-" targetTriple) "-Wl,-add_split_seg_info";
in
stdenv.mkDerivation {
  pname = "puredarwin-icucore";
  version = "76.1";

  src = icuSrc;

  nativeBuildInputs = [ stdenv.cc ];

  # a mac build host runs the x86_64 configure tests through rosetta, an explicit --build keeps it a cross build
  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    mkdir -p native-build
    ( cd native-build
      ../source/configure \
        --disable-tests --disable-samples --disable-extras \
        --disable-icuio
      make -j"$NIX_BUILD_CORES"
    )

    # -Wl,-fixup_chains everywhere below: same eager-bind fix as
    # corefoundation.nix/iokit.nix - PD's dyld lazy-binding path is fragile,
    # these dylibs' own internal calls need to not go through it.
    mkdir -p build
    ( cd build
      CC=${darwinCrossToolchain}/bin/${targetTriple}-clang \
      CXX=${darwinCrossToolchain}/bin/${targetTriple}-clang++ \
      AR=${darwinCrossToolchain}/bin/${targetTriple}-ar \
      RANLIB=${darwinCrossToolchain}/bin/${targetTriple}-ranlib \
      CFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include ${lib.optionalString (!isArmv6) "-mmacosx-version-min=26.5"}" \
      CXXFLAGS="-isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include ${lib.optionalString (!isArmv6) "-mmacosx-version-min=26.5"} ${lib.optionalString isArmv6 "-O1"}" \
      LDFLAGS="-fuse-ld=${nativeLd}/bin/ld ${splitSeg} -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib ${lib.optionalString (!isArmv6) "-Wl,-platform_version,macos,26.5,26.5 -Wl,-fixup_chains"} -L${libcxxabiDylib}/usr/lib -L${libcxxDylib}/usr/lib -lc++ -lSystem ${lib.optionalString (compilerRt != null) "${compilerRt}/lib/libcompiler_rt.a"}" \
      ../source/configure \
        --host=${targetTriple}${lib.optionalString stdenv.buildPlatform.isDarwin " --build=${stdenv.buildPlatform.config}"} \
        --with-cross-build=$PWD/../native-build \
        --disable-renaming \
        --disable-tests --disable-samples --disable-extras --disable-icuio \
        --disable-tools \
        --with-data-packaging=library
    )

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -C build -j"$NIX_BUILD_CORES"
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib $out/include/unicode
    cp -a source/common/unicode/. $out/include/unicode/
    cp -a source/i18n/unicode/. $out/include/unicode/

    substituteInPlace $out/include/unicode/uconfig.h \
      --replace-fail '#define U_DISABLE_RENAMING 0' '#define U_DISABLE_RENAMING 1'

    # lib/ holds the data library and stubdata/ an empty one of the same name, lib/ wins
    for f in build/lib/*.dylib build/stubdata/*.dylib; do
      [ -e "$f" ] || continue
      [ -L "$f" ] && continue
      # the real data library is in lib/, the stub one must not replace it
      [ -e "$out/usr/lib/$(basename "$f")" ] && continue
      cp "$f" "$out/usr/lib/$(basename "$f")"
    done
    # a 4 KB stub instead of the data means every locale lookup fails, so stop here
    [ "$(stat -c %s "$out/usr/lib/libicudata.76.1.dylib")" -gt 1000000 ] || { echo "icucore: libicudata is the stub" >&2; exit 1; }
    for f in "$out"/usr/lib/*.dylib; do
      name=$(basename "$f")
      ${darwinCrossToolchain}/bin/${targetTriple}-install_name_tool \
        -id "/usr/lib/$name" "$f"
      for dep in libicuuc.76.dylib libicudata.76.dylib libicui18n.76.dylib; do
        ${darwinCrossToolchain}/bin/${targetTriple}-install_name_tool \
          -change "$dep" "/usr/lib/$dep" "$f" 2>/dev/null || true
      done
      # ldid has no riscv64 cpu type and aborts on those files, that kernel does not check signatures
      case "${targetTriple}" in riscv64*) ;; *) ${ldid}/bin/ldid -S "$f" ;; esac
    done
    ln -s libicuuc.76.1.dylib $out/usr/lib/libicuuc.76.dylib
    ln -s libicudata.76.1.dylib $out/usr/lib/libicudata.76.dylib
    ln -s libicui18n.76.1.dylib $out/usr/lib/libicui18n.76.dylib

    # Unversioned "development" symlinks. Upstream ICU installs these; this
    # build assembles the libraries by hand and so did not. CMake's FindICU
    # (and any plain -licuuc) resolves through find_library, which looks for
    # libicudata.dylib and never finds the versioned name on its own.
    ln -s libicuuc.76.1.dylib $out/usr/lib/libicuuc.dylib
    ln -s libicudata.76.1.dylib $out/usr/lib/libicudata.dylib
    ln -s libicui18n.76.1.dylib $out/usr/lib/libicui18n.dylib

    # The headers install to $out/include but the libraries to $out/usr/lib, so
    # no single prefix describes this package and every <prefix>/lib lookup
    # misses - CMake's FindICU reads the version out of the headers and then
    # reports the libraries missing. Mirror them at $out/lib so the package
    # looks like an ordinary one. Relative targets, so they still resolve once
    # the tree is copied into the image (/lib/libicuuc.dylib ->
    # /usr/lib/libicuuc.76.1.dylib).
    mkdir -p $out/lib
    for f in "$out"/usr/lib/libicu*.dylib; do
      ln -s "../usr/lib/$(basename "$f")" "$out/lib/$(basename "$f")"
    done

    # Upstream ICU ships these; this build assembles the library by hand and so
    # never generated them. Anything that asks for ICU through pkg-config -
    # harfbuzz's meson icu option, WebKit - needs them to find it at all.
    mkdir -p $out/lib/pkgconfig
    for mod in uc i18n; do
      case $mod in
        uc)   libs="-licuuc -licudata" ;;
        i18n) libs="-licui18n -licuuc -licudata" ;;
      esac
      cat > "$out/lib/pkgconfig/icu-$mod.pc" <<PCEOF
prefix=$out
libdir=$out/usr/lib
includedir=$out/include

Name: icu-$mod
Description: International Components for Unicode
Version: 76.1
Libs: -L''${libdir} $libs
Cflags: -I''${includedir}
PCEOF
    done

    echo 'static int puredarwin_icucore_placeholder;' > placeholder.c
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -c placeholder.c -o placeholder.o
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib -fuse-ld=${nativeLd}/bin/ld \
      -nostdlib -L${libSystem}/usr/lib -L"$out/usr/lib" \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      ${lib.optionalString (!isArmv6) "-Wl,-platform_version,macos,26.5,26.5"} \
      -Wl,-install_name,/usr/lib/libicucore.A.dylib \
      -compatibility_version 1 -current_version 1 \
      -Wl,-reexport_library,"$out/usr/lib/libicuuc.76.1.dylib" \
      -Wl,-reexport_library,"$out/usr/lib/libicudata.76.1.dylib" \
      -Wl,-reexport_library,"$out/usr/lib/libicui18n.76.1.dylib" \
      ${lib.optionalString (!isArmv6) "-Wl,-fixup_chains"} \
      -lSystem \
      -o "$out/usr/lib/libicucore.A.dylib" placeholder.o
    ln -s libicucore.A.dylib $out/usr/lib/libicucore.dylib

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    license = licenses.icu;
    description = "Real ICU, cross-built for x86_64-apple-darwin (libicuuc/libicudata/libicui18n) to back libicucore.A.dylib";
    platforms = platforms.unix;
  };
}
