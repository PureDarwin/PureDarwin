# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, targetTriple ? "x86_64-apple-darwin20.4"
, nativeLd
, libSystem
, corefoundation
, iokit
, compilerRt ? null
, isArmv6 ? lib.hasPrefix "armv6-" targetTriple
, src
# Apple's getty and login (system_cmds, from FreeBSD) with PureDarwin's changes, and the program that
# names the account the console logs in without a password
, consoleSrc ? ../../../src/Userspace/CLI/Base/system_cmds
, appleSdk
}:

let
in
stdenv.mkDerivation {
  pname = "puredarwin-launchd";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    ${darwinCrossToolchain}/bin/${targetTriple}-clang \
      -isysroot "$DARWIN_SDK_ROOT" \
      -I${libSystem}/pd-xpc-dev/include \
      -I${corefoundation}/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -F${iokit}/System/Library/Frameworks \
      -Wl,-dylinker_install_name,/usr/lib/dyld \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libXPC_launchd_static.a \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libXPC_launchd_mig_static.a \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libXPC_libxpc_static.a \
      -Wl,-U,_OBJC_CLASS_\$_NSObject \
      -Wl,-U,_OBJC_METACLASS_\$_NSObject \
      -Wl,-U,__objc_empty_cache \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libXPC_libinfo_static.a \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libXPC_libnv_static.a \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libXPC_libignition_static.a \
      -Wl,-force_load,${libSystem}/pd-xpc-dev/lib/libCrashReporterClient.a \
      ${lib.optionalString (!isArmv6) "-Wl,-fixup_chains"} \
      -lCoreFoundation -framework IOKit -lSystem ${lib.optionalString (compilerRt != null) "${compilerRt}/lib/libcompiler_rt.a"} \
      ${src}/src/Libraries/XPC/launchd/pd_launchd_main.c \
      -o launchd

    # the console session: getty on /dev/console runs login, which asks for a password
    # (or logs the first person in while that account has none, see pd_autologin.c)
    cc() {
      ${darwinCrossToolchain}/bin/${targetTriple}-clang \
        -isysroot "$DARWIN_SDK_ROOT" -O2 -D_DARWIN_C_SOURCE -Wno-deprecated-declarations \
        -fuse-ld=${nativeLd}/bin/ld -nostdlib \
        -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
        -L${libSystem}/usr/lib \
        -Wl,-dylinker_install_name,/usr/lib/dyld \
        -Wl,-platform_version,macos,26.5,26.5 \
        ${lib.optionalString (!isArmv6) "-Wl,-fixup_chains"} \
        "$@" -lSystem
    }
    cc ${consoleSrc}/getty/{main,init,subr,chat,getcap}.c -I${consoleSrc}/getty -o getty
    cc ${consoleSrc}/login/login.c -I${consoleSrc}/login -o login
    cc ${consoleSrc}/login/pd_autologin.c -o pd-autologin

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/pd-sbin
    cp launchd $out/pd-sbin/
    install -Dm755 getty $out/usr/libexec/getty
    install -Dm755 pd-autologin $out/usr/libexec/pd-autologin
    install -Dm755 login $out/usr/bin/login
    install -Dm644 ${consoleSrc}/getty/com.apple.getty.plist $out/System/Library/LaunchDaemons/com.apple.getty.plist
    runHook postInstall
  '';

  dontFixup = true;

  passthru.licenceSrcs = [ consoleSrc ];

  meta = with lib; {
    description = "PureDarwin/XPC launchd (bootstrap-namespace PID 1)";
    # Apple's launchd code (Apache-2.0) and PureDarwin's own
    # getty is BSD-3-Clause and login BSD-4-Clause, both FreeBSD's through Apple's system_cmds
    license = with licenses; [ asl20 mpl20 bsd2 bsd3 bsdOriginal ];
    platforms = platforms.unix;
  };
}
