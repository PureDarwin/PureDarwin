{
  stdenv,
  lib,
  darwinCrossToolchain,
  nativeLd,
  libSystem,
  appleSdk,
  libdrmSrc,
  targetTriple ? "arm64-apple-darwin20.4",
  ...
}:

# msmsync: PDDRMmsm's binary syncobjs on raw ioctls, no mesa or libdrm
# drm.h from libdrm's copy of the uapi, msm_drm.h from the driver's own
stdenv.mkDerivation {
  pname = "puredarwin-msmsync";
  version = "0.1";

  src = libdrmSrc;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -I${../../../src/Kernel/Extensions/Graphics/PDDRMmsm/include/uapi/drm} -Iinclude/drm \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${../../../src/Tools/msm-drm/msmsync.c} -o msmsync -lSystem
    # v3-capture, built for PureDarwin to compare against its Linux run
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -I${../../../src/Kernel/Extensions/Graphics/PDDRMmsm/include/uapi/drm} -Iinclude/drm \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${../../../src/Kernel/Extensions/Graphics/PDDRMmsm/tools/a690-capture/v3-capture.c} -o v3-capture -lSystem
    # a crash backtrace for programs there is no debugger for (DYLD_INSERT_LIBRARIES=/usr/lib/pdcrash.dylib)
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O1 -Wall -dynamiclib -install_name /usr/lib/pdcrash.dylib \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${../../../src/Tools/msm-drm/pdcrash.c} -o pdcrash.dylib -lSystem
    # GL texture uploads timed as neuwld does them, against Linux on the same GPU
    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$SDK" -mmacosx-version-min=26.5 -O2 -Wall \
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      ${../../../src/Tools/msm-drm/glupload.c} -o glupload -lSystem
    runHook postBuild
  '';

  installPhase = ''
    install -Dm755 msmsync $out/usr/sbin/msmsync
    install -Dm755 v3-capture $out/usr/sbin/v3-capture
    install -Dm755 pdcrash.dylib $out/usr/lib/pdcrash.dylib
    install -Dm755 glupload $out/usr/sbin/glupload
  '';

  dontFixup = true;

  meta = with lib; {
    description = "msm drm syncobj check";
    license = licenses.mpl20;
    platforms = platforms.unix;
  };
}
