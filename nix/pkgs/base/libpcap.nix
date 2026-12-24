# libpcap.nix - packet capture over the kernel's BPF devices, as a static archive
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, flex
, bison
, darwinCrossToolchain
, nativeLd
, libSystem
, libpcap
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-libpcap";
  inherit (libpcap) version src;

  nativeBuildInputs = [ flex bison ];

  configurePhase = ''
    runHook preConfigure
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export CPPFLAGS="-I${libSystem}/usr/include"
    export CFLAGS="-O2 -isysroot $SDK -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector"
    export LDFLAGS="-isysroot $SDK -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    ./configure --host=${targetTriple} --build=$(cc -dumpmachine) --prefix=$out \
      --with-pcap=bpf --disable-shared --disable-universal --disable-usb --disable-bluetooth --disable-dbus \
      --disable-rdma --disable-remote --without-libnl
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES libpcap.a
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/lib $out/include/pcap
    cp libpcap.a $out/lib/
    cp pcap.h pcap-bpf.h pcap-namedb.h $out/include/
    cp pcap/*.h $out/include/pcap/
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "libpcap, cross-built for PureDarwin";
    platforms = lib.platforms.unix;
  };
}
