{ lib
, llvmPackages
, cmake
, zlib
, nativeLd
}:

# ctfconvert, ctfmerge and ctf_insert for the build host, so the kernel build can turn its
# dSYM into CTF and put it in the kernel, which dtrace's translators need for kernel types.
let
  stdenv = llvmPackages.libcxxStdenv;
  src = lib.fileset.toSource {
    root = ../../..;
    fileset = lib.fileset.unions [
      ../../../tools/dtrace_ctf
      ../../../tools/cctools/include
    ];
  };
  # ctf_insert is a cctools misc tool, built the way native-ld builds its host tools
  ctfInsert = nativeLd.overrideAttrs (old: {
    pname = "puredarwin-ctf-insert";
    # the PD kernel keeps LC_SEGMENT_SPLIT_INFO for the KC builder, ctf_insert has to carry it
    patches = (old.patches or [ ]) ++ [ ./ctf-insert-split-info.patch ];
    buildPhase = ''
      runHook preBuild
      ninja -C build-nix-native host_ctf_insert
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      mkdir -p $out/bin
      cp build-nix-native/tools/cctools/misc/ctf_insert $out/bin/ctf_insert
      runHook postInstall
    '';
  });
in
stdenv.mkDerivation {
  pname = "puredarwin-dtrace-ctf-host";
  version = "0.1";

  inherit src;
  nativeBuildInputs = [ cmake ];
  buildInputs = [ zlib ];

  dontUseCmakeConfigure = true;

  buildPhase = ''
    runHook preBuild
    H=$PWD/tools/dtrace_ctf/linux-host
    CI=$PWD/tools/cctools/include
    # cctools' foreign sys/_types.h hands off to the system one on __APPLE__, glibc has none
    mkdir -p after/sys
    sed 's/|| defined(__APPLE__) //' $CI/foreign/sys/_types.h > after/sys/_types.h
    FLAGS="-include $H/pd_host.h -I$H -I$CI -I$CI/foreign -idirafter $PWD/after -Wno-int-conversion"
    cmake -S $H -B build -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_FLAGS="$FLAGS" -DCMAKE_CXX_FLAGS="$FLAGS" \
      -DZLIB_INCLUDE_DIR=${zlib.dev}/include \
      -DZLIB_LIBRARY=${zlib.out}/lib/libz${stdenv.hostPlatform.extensions.sharedLibrary} \
      -DZLIB_LIBRARY_RELEASE=${zlib.out}/lib/libz${stdenv.hostPlatform.extensions.sharedLibrary}
    make -C build -j$NIX_BUILD_CORES host_ctfconvert host_ctfmerge host_ctfdump
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/bin
    cp build/dtrace_ctf/tools/ctfconvert build/dtrace_ctf/tools/ctfmerge build/dtrace_ctf/tools/ctfdump $out/bin/
    cp ${ctfInsert}/bin/ctf_insert $out/bin/
    runHook postInstall
  '';

  meta = with lib; {
    description = "CTF tools for the build host: ctfconvert, ctfmerge, ctfdump and ctf_insert";
    # the tools link the in-tree libdwarf, LGPL, they run at build time and ship nothing of it
    license = [ licenses.cddl licenses.apsl20 licenses.lgpl21Plus ];
    platforms = platforms.linux;
  };
}
