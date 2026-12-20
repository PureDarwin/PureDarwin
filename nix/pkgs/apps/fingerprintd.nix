{ stdenv, lib, darwinCrossToolchain, nativeLd, appleSdk, libSystem, iokit, corefoundation, ldid
, openssl, clang

, src ? ../../../src/Userspace/Daemons/fingerprintd
, accountsSrc ? ../../../src/Userspace/Argon/loginwindow
, controlVaultKextHeaders ? ../../../src/Kernel/Extensions/Input/PDControlVault
, testSrc ? ../../../src/Tests/fingerprintd
, cryptoHeaders ? ../../../src/Libraries/CommonCrypto/include
, targetTriple ? "x86_64-apple-darwin20.4" }:

# fingerprintd, the fingerprint service, with its reader backends, and fingerprintctl. The
# records, policy and backend code are tested and fuzzed on the build host first, a failure
# fails the build. Every backend is built for every architecture: one whose reader has no
# kernel driver there is simply never found.
stdenv.mkDerivation {
  pname = "puredarwin-fingerprintd";
  version = "0.1";
  inherit src;
  nativeBuildInputs = [ ldid clang ];
  buildInputs = [ openssl ];
  dontConfigure = true;
  dontFixup = true;
  dontStrip = true;

  buildPhase = ''
    runHook preBuild
    cv=backends/controlvault
    includes="-I. -I$cv -I${controlVaultKextHeaders}"
    host="-std=c11 -D_DEFAULT_SOURCE -D_GNU_SOURCE -Wall -Wextra -Werror -Wno-deprecated-declarations -g $includes"
    common_src="fp_crypto_common.c store.c fp_policy.c fp_backends.c $cv/cv_rsa.c $cv/cv_proto.c $cv/cv_session.c $cv/cv_backend.c"

    # the unit tests against the simulated reader, with the sanitizers on
    gcc $host -fsanitize=address,undefined -fno-sanitize-recover=all ${testSrc}/fp_test.c ${testSrc}/fp_crypto_openssl.c \
      $common_src -lcrypto -o fp_test
    ./fp_test

    # whatever a reader or a damaged disk gives: 200000 runs of the frame, parameter and record parsers
    clang $host -fsanitize=fuzzer,address,undefined ${testSrc}/fp_fuzz.c fp_crypto_common.c $cv/cv_proto.c store.c \
      ${testSrc}/fp_crypto_openssl.c -lcrypto -o fp_fuzz
    ./fp_fuzz -runs=200000 -max_len=20000 -seed=1 2>&1 | tail -n 3

    export SDK="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    cc=${darwinCrossToolchain}/bin/${targetTriple}-clang
    common="-isysroot $SDK -mmacosx-version-min=26.5 -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Werror \
      $includes -I${accountsSrc} -I${cryptoHeaders} -I${cryptoHeaders}/Private -I${libSystem}/usr/include"
    link="-isysroot $SDK -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -L${libSystem}/usr/lib -L${corefoundation}/usr/lib -F${iokit}/System/Library/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5"
    mkdir -p objs
    daemon=""
    for f in fingerprintd fp_crypto_cc fp_crypto_common store fp_policy fp_backends \
        $cv/cv_rsa $cv/cv_proto $cv/cv_session $cv/cv_usb $cv/cv_backend; do
      o=objs/$(basename $f).o
      $cc $common -c $f.c -o $o
      daemon="$daemon $o"
    done
    for f in fingerprintctl fp_client; do
      $cc $common -c $f.c -o objs/$f.o
    done
    $cc $common -Wno-unused-parameter -c ${accountsSrc}/pdaccounts_client.c -o objs/pdaccounts_client.o
    $cc $link $daemon objs/pdaccounts_client.o -framework IOKit -lCoreFoundation -lSystem -o fingerprintd
    $cc $link objs/fingerprintctl.o objs/fp_client.o objs/pdaccounts_client.o -lSystem -o fingerprintctl
    # each reader kext opens only for a process carrying its entitlement
    ldid -Sfingerprintd.entitlements fingerprintd
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 fingerprintd "$out/usr/libexec/fingerprintd"
    install -Dm755 fingerprintctl "$out/usr/bin/fingerprintctl"
    install -Dm644 org.puredarwin.fingerprintd.plist "$out/System/Library/LaunchDaemons/org.puredarwin.fingerprintd.plist"
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin fingerprint service with reader backends (ControlVault, matching on the chip)";
    license = with licenses; [ mpl20 bsd2 ];
    platforms = platforms.unix;
  };
}
