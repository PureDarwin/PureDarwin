{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, libdrmSrc
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# vdrmsmoke and vkmstest: the virtio-gpu render and card nodes (PDDRMvirtio) on raw ioctls, no mesa or libdrm
stdenv.mkDerivation {
  pname = "puredarwin-vdrmsmoke";
  version = "0.1";

  src = libdrmSrc;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc() {
      ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -Iinclude/drm \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      "$@" -lSystem
    }
    cc ${../../../src/Tools/virtgpu-drm/vdrmsmoke.c} -o vdrmsmoke
    cc ${../../../src/Tools/virtgpu-drm/vkmstest.c} -o vkmstest
    runHook postBuild
  '';

  installPhase = ''
    install -Dm755 vdrmsmoke $out/usr/local/bin/vdrmsmoke
    install -Dm755 vkmstest $out/usr/local/bin/vkmstest
  '';

  dontFixup = true;

  meta = with lib; {
    description = "virtio-gpu drm node check";
    license = licenses.mpl20;
    platforms = platforms.unix;
  };
}
