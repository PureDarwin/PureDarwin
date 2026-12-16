# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, bison
, flex
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let

  migcomSrcs = [
    "error.c" "global.c" "header.c" "mig.c" "routine.c" "server.c"
    "statement.c" "string.c" "type.c" "user.c" "utils.c"
  ];
in
stdenv.mkDerivation {
  pname = "puredarwin-migcom";
  version = "0.1";

  src = ../../../tools/mig;

  nativeBuildInputs = [ bison flex ];

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    yacc -d -b y parser.y
    lex -o lexxer.yy.c lexxer.l

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"

    CFLAGS="-std=gnu89 -D__private_extern__= -DMIG_VERSION=\"0.1\" -isysroot $DARWIN_SDK_ROOT -I. -I${libSystem}/usr/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0"
    LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -Wl,-undefined,dynamic_lookup -lSystem"

    mkdir -p out
    objs=""
    source ${../../lib/pcc.sh}
    for src in ${lib.concatStringsSep " " migcomSrcs} y.tab.c lexxer.yy.c; do
      name="$(basename "$src" .c)"
      obj="out/$name.o"
      pcc $CC $CFLAGS -c "$src" -o "$obj"
      objs="$objs $obj"
    done
    pcc_wait
    $CC $LDFLAGS -o out/migcom $objs
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/libexec
    cp out/migcom $out/usr/libexec/migcom
    mkdir -p $out/usr/bin
    install -m755 mig.sh $out/usr/bin/mig
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "Real Mach-O migcom + mig.sh, for PureDarwin's own image (not the native host-tool build used during our Nix build)";
    # tools/mig is Apple's bootstrap_cmds mig: APSL 2.0, each file also keeps its Carnegie Mellon Mach notice
    license = [ licenses.apsl20 ];
    platforms = platforms.unix;
  };
}
