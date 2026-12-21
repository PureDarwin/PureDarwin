# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# rsync(1): openrsync as Apple ships it since macOS 15, ISC. The upstream one can't compress (-z) yet
{ stdenv
, lib
, fetchzip
, darwinCrossToolchain
, nativeLd
, libSystem
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  # macOS has a libsbuf, here FreeBSD's sbuf is compiled in, from the copy the kernel's driver layer uses
  sbuf = ../../../src/Kernel/fbsdkpi/haiku/freebsd_network;
  # the humanize_number of libutil.dylib and the header top has for it
  humanize = ../../../src/Userspace/CLI/Disk/gpt/compat/humanize_number.c;
  libutilHeader = ../../../src/Userspace/CLI/System/top/pd/libutil.h;
  variantHeader = ../../../src/Libraries/libSystem/libc/os/variant_private.h;
  # what Apple's headers bring in on their own
  shim = builtins.toFile "openrsync-pd.h" ''
    #include <sys/types.h>
    #include <sys/time.h>
    #include <stdarg.h>
    #include <libkern/OSByteOrder.h>
    #define __va_list va_list
    #define roundup2(x, y) (((x) + ((y) - 1)) & ~((y) - 1))
    #define _DIAGASSERT(x) ((void)0)
    #define __type_fit(t, v) 1
    /* K for 1024 bytes, not Ki, humanize_number has no other here */
    #define HN_IEC_PREFIXES 0
    #include <netinet/in.h>
    #include <resolv.h>
  '';
in
stdenv.mkDerivation rec {
  pname = "puredarwin-openrsync";
  version = "184";
  src = fetchzip {
    url = "https://github.com/apple-oss-distributions/rsync/archive/refs/tags/rsync-${version}.tar.gz";
    # the archive also holds the old GPL rsync, which is not used and not kept
    postFetch = ''
      find $out -mindepth 1 -maxdepth 1 ! -name openrsync -exec rm -rf {} +
    '';
    sha256 = "0ar0506wnxlgznl3jpdcimpxbnarfv7hy6ry6pqjcf684nc8adxa";
  };

  buildPhase = ''
    runHook preBuild
    SDK=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
    mkdir -p pd/sys pd/os
    cp ${sbuf}/fbsd_subr_sbuf.c pd/sbuf.c
    cp ${sbuf}/compat/sys/sbuf.h pd/sys/sbuf.h
    cp ${humanize} pd/humanize_number.c
    cp ${libutilHeader} pd/libutil.h
    cp ${variantHeader} pd/os/variant_private.h
    cp ${shim} pd/shim.h
    echo '#include <sys/sbuf.h>' > pd/usbuf.h
    touch pd/namespace.h
    cd openrsync
    # its own MD4 and base64, there is no libmd and no libresolv b64_ntop
    sed -i 's/__APPLE__/USE_LIBMD/' md4.h
    sed -i 's/HAVE_B64_NTOP 1/HAVE_B64_NTOP 0/' config.h
    ${darwinCrossToolchain}/bin/${targetTriple}-clang -isysroot $SDK -mmacosx-version-min=26.5 -O2 \
      -Wno-deprecated-non-prototype -Wno-strict-prototypes -include ../pd/shim.h -include ../pd/libutil.h \
      -I. -I../pd -I${libSystem}/usr/include \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 \
      $(ls *.c | grep -vx tests.c) zlib/*.c ../pd/sbuf.c ../pd/humanize_number.c -lSystem -o rsync.bin
    cd ..
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 openrsync/rsync.bin $out/usr/bin/rsync
    install -Dm644 openrsync/rsync.1 $out/usr/share/man/man1/rsync.1
    install -Dm644 openrsync/LICENSE.md $out/usr/share/doc/openrsync/LICENSE.md
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "openrsync, the BSD-licensed rsync, from Apple's rsync project";
    homepage = "https://github.com/apple-oss-distributions/rsync";
    license = lib.licenses.isc;
    platforms = lib.platforms.unix;
  };
}
