# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, openssl
, perl
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
# libraries used from several threads, such as Security, need OpenSSL's locking
, withThreads ? false
}:

let
  # OpenSSL picks its ABI from its own Configure target name rather than from
  # the triple, so it has to be selected alongside targetTriple or the build
  # emits objects for the wrong architecture.
  isRiscv64 = lib.hasPrefix "riscv64" targetTriple;
  # OpenSSL has no darwin riscv64 target, this one is darwin64-arm64 without -arch
  riscv64Conf = builtins.toFile "darwin64-riscv64.conf" ''
    my %targets = (
      "darwin64-riscv64" => {
        inherit_from => [ "darwin-common" ],
        CFLAGS => add("-Wall"),
        lib_cppflags => add("-DL_ENDIAN"),
        bn_ops => "SIXTY_FOUR_BIT_LONG",
        perlasm_scheme => "macosx",
      },
    );
  '';
  opensslTarget =
    if lib.hasPrefix "arm64" targetTriple then "darwin64-arm64-cc"
    else if isRiscv64 then "--config=${riscv64Conf} darwin64-riscv64"
    else "darwin64-x86_64-cc";
  # x86_64 keeps its perlasm so AES-NI, PCLMUL, SHA-NI and AVX2 paths are used
  # at run time via OPENSSL_ia32cap; arm64 is not yet tested with asm.
  asmFlag = lib.optionalString (lib.hasPrefix "arm64" targetTriple || isRiscv64) "no-asm";
in
stdenv.mkDerivation {
  pname = "puredarwin-openssl${lib.optionalString withThreads "-threads"}";
  inherit (openssl) version;
  src = openssl.src;

  nativeBuildInputs = [ perl ];

  configurePhase = ''
    runHook preConfigure

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export STRIP="${darwinCrossToolchain}/bin/${targetTriple}-strip"
    export CPPFLAGS="-I${libSystem}/usr/include"
    export CFLAGS="-isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DOPENSSL_NO_APPLE_CRYPTO_RANDOM"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-Z -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -Wl,-undefined,dynamic_lookup -lSystem"

    perl ./Configure ${opensslTarget} \
      ${asmFlag} no-shared no-tests no-async no-engine no-dso ${lib.optionalString (!withThreads) "no-threads"} \
      --prefix=$out \
      --openssldir=/etc/ssl \
      $CFLAGS

    # OpenSSL's generated Makefile hardcodes its own CC/AR/RANLIB/CROSS_COMPILE
    # detection from the Configure target name (which assumes
    # Xcode's cc) - force our cross tools in unconditionally.
    sed -i \
      -e "s|^CC=.*|CC=$CC|" \
      -e "s|^AR=.*|AR=$AR|" \
      -e "s|^RANLIB=.*|RANLIB=$RANLIB|" \
      Makefile

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES build_sw
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    make install_sw
    # the guest looks for openssl.cnf and the trust store where the image puts them, /etc/ssl, instead of a
    # store path that only exists on the build machine. DESTDIR keeps these files in $out/etc/ssl, the
    # image copies them to /etc/ssl
    make install_ssldirs DESTDIR=$out
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    platforms = platforms.unix;
  };
}
