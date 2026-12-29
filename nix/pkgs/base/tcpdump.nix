# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# tcpdump, the network packet printer, cross-built for PureDarwin against the PD libpcap
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, libpcap
, tcpdump
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

stdenv.mkDerivation {
  pname = "puredarwin-tcpdump";
  inherit (tcpdump) version src;

  configurePhase = ''
    runHook preConfigure
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PATH="${darwinCrossToolchain}/bin:$PATH"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export AR="${darwinCrossToolchain}/bin/${targetTriple}-ar"
    export RANLIB="${darwinCrossToolchain}/bin/${targetTriple}-ranlib"
    export CFLAGS="-O2 -isysroot $DARWIN_SDK_ROOT -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I${libSystem}/usr/include -I${libpcap}/include"
    export LDFLAGS="-isysroot $DARWIN_SDK_ROOT -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${libpcap}/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"

    # pcap-config points configure at the PureDarwin libpcap instead of a host one
    cat > pcap-config <<EOF
#!${stdenv.shell}
case "\$1" in
  --cflags) echo "-I${libpcap}/include" ;;
  --libs) echo "${libpcap}/lib/libpcap.a" ;;
  --static) echo "${libpcap}/lib/libpcap.a" ;;
  *) echo "" ;;
esac
EOF
    chmod +x pcap-config
    export PCAP_CONFIG="$PWD/pcap-config"

    ./configure \
      --host=${targetTriple} \
      --build=$(cc -dumpmachine) \
      --prefix=/usr \
      --bindir=/usr/sbin \
      --mandir=/usr/share/man \
      --disable-local-libpcap \
      --without-crypto \
      --without-smi \
      --without-cap-ng

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    make -j$NIX_BUILD_CORES
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 tcpdump $out/usr/sbin/tcpdump
    install -Dm644 tcpdump.1 $out/usr/share/man/man1/tcpdump.1
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "tcpdump, the network packet printer, cross-built for PureDarwin";
    license = licenses.bsd3;
    platforms = platforms.unix;
  };
}
