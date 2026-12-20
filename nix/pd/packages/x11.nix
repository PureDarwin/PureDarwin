# x11.nix - the X11 stack, a part of packages.nix
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage, ... }:

{
  # the Apache Portable Runtime and APR-util, which macOS ships in /usr/lib and apps such as iTerm2 link
  apr = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-apr";
    version = pkgs.apr.version;
    src = pkgs.apr.src;
    # configure cannot run its probes when cross compiling, these are the answers for xnu
    preConfigureExtra = ''
      export ac_cv_file__dev_zero=yes ac_cv_func_setpgrp_void=yes ac_cv_struct_rlimit=yes
      export apr_cv_process_shared_works=yes apr_cv_mutex_robust_shared=no apr_cv_mutex_recursive=yes
      export apr_cv_tcp_nodelay_with_cork=no apr_cv_accept4=no apr_cv_dup3=no apr_cv_epoll=no
      export apr_cv_epoll_create1=no apr_cv_sock_cloexec=no apr_cv_gai_addrconfig=no
      export ac_cv_sizeof_struct_iovec=16 ac_cv_sizeof_pid_t=4 ac_cv_sizeof_ssize_t=8
      export ac_cv_sizeof_size_t=8 ac_cv_sizeof_off_t=8 ac_cv_sizeof_ino_t=8
      # xnu's strerror_r is the POSIX one, returning int
      export ac_cv_strerror_r_rc_int=yes
    '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  aprutil = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-aprutil";
    version = pkgs.aprutil.version;
    src = pkgs.aprutil.src;
    deps = [ self.apr self.expat ];
    # apr-1-config and APR's installed libtool hand back the compiler wrapper from APR's own build directory,
    # which is gone by now, so put this build's wrapper at that path
    preConfigureExtra = ''
      export CPP="$CC -E"
      mkdir -p /build/apr-${pkgs.apr.version}/.pd-cc
      ln -sf "$CC" /build/apr-${pkgs.apr.version}/.pd-cc/cc
    '';
    configureFlags = [
      "--with-apr=${self.apr}"
      "--with-expat=${self.expat}"
      "--without-crypto" "--without-openssl" "--without-nss" "--without-commoncrypto"
      "--with-dbm=sdbm" "--without-gdbm" "--without-ndbm" "--without-berkeley-db"
      "--without-pgsql" "--without-mysql" "--without-sqlite2" "--without-sqlite3"
      "--without-oracle" "--without-freetds" "--without-odbc" "--without-ldap" "--without-iconv"
    ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  pcreStatic = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-pcre";
    version = pkgs.pcre.version;
    src = pkgs.pcre.src;
    configureFlags = [ "--enable-utf8" "--enable-unicode-properties" "--disable-cpp" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  # LibreSSL 3.3.6 is what macOS ships at libcrypto.46 and libssl.48, its openssl and other tools use the
  # interfaces later releases dropped
  libresslStatic = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libressl";
    version = "3.3.6";
    src = pkgs.fetchurl {
      url = "https://ftp.openbsd.org/pub/OpenBSD/LibreSSL/libressl-3.3.6.tar.gz";
      hash = "sha256-PyiEk2XhGQ2yuvkBT/loYBLCWxym34s6CF94niT+S5o=";
    };
    configureFlags = [ "--disable-tests" "--disable-hardening" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libeditStatic = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libedit-static";
    inherit (pkgs.libedit) version src;
    deps = [ self.ncurses ];
    configureFlags = [ "--disable-examples" "--disable-nls" ];
    preConfigureExtra = ''export CFLAGS="$CFLAGS -I${self.ncurses}/include/ncursesw"'';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxarStatic = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xar-static";
    inherit (pkgs.xar) version;
    # the library lives in the xar/ subdirectory of the Apple xar source, patched as nixpkgs does
    src = pkgs.runCommand "xar-src-${pkgs.xar.version}" { } ''
      cp -R ${pkgs.applyPatches { inherit (pkgs.xar) src patches; patchFlags = [ "-p1" ]; }}/xar $out
      chmod -R u+w $out
    '';
    deps = [ self.libxml2 self.openssl self.zlib self.bzip2 ];
    nativeDeps = [ pkgs.autoconf pkgs.automake pkgs.libtool ];
    configureFlags = [ "--without-lzma" ];
    preConfigureExtra = ''
      autoreconf -fi
      # its configure resets CFLAGS, so the include paths go through the compiler wrapper
      sed -i 's|-Qunused-arguments|-Qunused-arguments -DHAVE_GETATTRLIST -DHAVE_SETATTRLIST -include unistd.h -I${self.libxml2}/include/libxml2 -I${self.openssl}/include -I${self.zlib}/include -I${self.bzip2}/include|' .pd-cc/cc
    '';
    # the command's object and the licence, for the xar command linked against the dylib
    postInstallExtra = ''
      install -Dm644 src/xar.o $out/share/xar/xar.o
      install -Dm644 LICENSE $out/share/xar/LICENSE
    '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  expat = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-expat";
    version = pkgs.expat.version;
    src = pkgs.expat.src;
    configureFlags = [
                    "--without-docbook"
                    "--without-examples"
                    "--without-tests"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  # the same expat with its API left visible: a static-only build hides every symbol, and only a shared build
  # marks the API default again, so a dylib made from the plain archive exported nothing
  expatExported = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-expat-exported";
    version = pkgs.expat.version;
    src = pkgs.expat.src;
    configureFlags = [ "--without-docbook" "--without-examples" "--without-tests" ];
    preConfigureExtra = ''
      export CPPFLAGS="$CPPFLAGS -DXML_ENABLE_VISIBILITY=1"
    '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  gettext = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
    pname = "puredarwin-gettext";
    version = pkgs.gettext.version;
    src = pkgs.gettext.src;
    deps = [ self.libiconv ];
    preConfigureExtra = ''
                    cd gettext-runtime
                  '';
    configureFlags = [
                    "--with-included-libintl"
                    "--with-libiconv-prefix=${self.libiconv}"
                    "--disable-java"
                    "--disable-csharp"
                    "--disable-libasprintf"
                    "--disable-rpath"
                    "--disable-dependency-tracking"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  i3statusShim = callPackage ../../pkgs/x11/i3status-shim.nix { };
  iceauth = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-iceauth";
    version = "1.0.11";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/iceauth-1.0.11.tar.xz";
                    sha256 = "sha256-nWM88NTR2Y4+8C0YZgNylYtgpnAW6Kcs0ECTqNj41Ok=";
                  };
    deps = [ pkgs.xorgproto self.libX11 self.libICE ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libICE = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libICE";
    version = pkgs.libICE.version;
    src = pkgs.libICE.src;
    deps = [ pkgs.xorgproto pkgs.xtrans ];
    preConfigureExtra = ''
                    export ac_cv_func_arc4random_buf=yes
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libSM = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libSM";
    version = pkgs.libSM.version;
    src = pkgs.libSM.src;
    deps = [ pkgs.xorgproto pkgs.xtrans self.libICE ];
    configureFlags = [
                    "--without-libuuid"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libX11 = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libX11";
    version = pkgs.libX11.version;
    src = pkgs.libX11.src;
    deps = [
                    pkgs.xorgproto
                    pkgs.xtrans
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    configureFlags = [
                    "--disable-specs"
                    "--enable-xlocaledir"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXau = callPackage ../../pkgs/x11/xvfb-stub-lib.nix {
    name = "Xau";
    version = pkgs.libxau.version or "1.0.12";
    pcName = "xau";
    pcDescription = "X authorization file management library";
    includeFrom = [ pkgs.libxau pkgs.xorgproto ];
    source = ''
                    void *XauGetBestAuthByAddr(unsigned int family, unsigned int address_length, const char *address, unsigned int number_length, const char *number, int types_length, char **types, const int *type_lengths) { (void)family; (void)address_length; (void)address; (void)number_length; (void)number; (void)types_length; (void)types; (void)type_lengths; return 0; }
                    void *XauReadAuth(const char *auth_file_name) { (void)auth_file_name; return 0; }
                    void XauDisposeAuth(void *auth) { (void)auth; }
                  '';
  };
  libXaw = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXaw";
    version = pkgs.libXaw.version;
    src = pkgs.libXaw.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXmu
                    self.libXpm
                    self.libXt
                    self.libSM
                    self.libICE
                  ];
    preConfigureExtra = ''
                    export CFLAGS="$CFLAGS -include limits.h"
                  '';
    postInstallExtra = ''
                    ln -sf libXaw7.a $out/lib/libXaw.a
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXcomposite = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXcomposite";
    version = pkgs.libXcomposite.version;
    src = pkgs.libXcomposite.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXfixes ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXcursor = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXcursor";
    version = pkgs.libXcursor.version;
    src = pkgs.libXcursor.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXfixes self.libXrender ];
    postInstallExtra = ''
                    mkdir -p .libXcursor-dylib
                    (
                      cd .libXcursor-dylib
                      ${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-ar x "$out/lib/libXcursor.a"
                      ${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-clang \
                        -isysroot "$DARWIN_SDK_ROOT" \
                        -mmacosx-version-min=26.5 \
                        -fuse-ld=${self.nativeLd}/bin/ld \
                        -nostdlib \
                        -dynamiclib \
                        -Wl,-install_name,/lib/libXcursor.1.dylib \
                        -Wl,-compatibility_version,1.0.0 \
                        -Wl,-current_version,1.0.2 \
                        -Wl,-undefined,dynamic_lookup \
                        -L${self.libSystem}/usr/lib \
                        -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${self.libSystem}/usr/lib/system/libdyld.dylib \
                        -o "$out/lib/libXcursor.1.dylib" \
                        ./*.o \
                        -lSystem
                    )
                    ln -sf libXcursor.1.dylib "$out/lib/libXcursor.dylib"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXdamage = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXdamage";
    version = pkgs.libXdamage.version;
    src = pkgs.libXdamage.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXfixes ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXdmcp = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXdmcp";
    version = pkgs.libxdmcp.version;
    src = pkgs.libxdmcp.src;
    deps = [ pkgs.xorgproto ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXext = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXext";
    version = pkgs.libXext.version;
    src = pkgs.libXext.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXau ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXfixes = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXfixes";
    version = pkgs.libXfixes.version;
    src = pkgs.libXfixes.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXfont2 = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXfont2";
    version = pkgs.libxfont_2.version;
    src = pkgs.libxfont_2.src;
    deps = [
                    pkgs.xorgproto
                    pkgs.xtrans
                    self.zlib
                    self.freetype2
                    self.libfontenc
                  ];
    configureFlags = [
                    "--disable-devel-docs"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXft = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXft";
    version = pkgs.libXft.version;
    src = pkgs.libXft.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXrender
                    self.freetype2
                    self.fontconfig
                    self.expat
                  ];
    nativeDeps = [ pkgs.util-macros ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXi = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXi";
    version = pkgs.libXi.version;
    src = pkgs.libXi.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXfixes
                  ];
    configureFlags = [
                    "--disable-malloc0returnsnull"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXmu = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXmu";
    version = pkgs.libXmu.version;
    src = pkgs.libXmu.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXt
                    self.libSM
                    self.libICE
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXpm = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXpm";
    version = pkgs.libXpm.version;
    src = pkgs.libXpm.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXrandr = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXrandr";
    version = pkgs.libXrandr.version;
    src = pkgs.libXrandr.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXrender self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXrender = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXrender";
    version = pkgs.libXrender.version;
    src = pkgs.libXrender.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXres = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXres";
    version = pkgs.libXres.version;
    src = pkgs.libXres.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libXt = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXt";
    version = pkgs.libXt.version;
    src = pkgs.libXt.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libICE
                    self.libSM
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libcroco = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
    pname = "puredarwin-libcroco";
    license = lib.licenses.lgpl2Plus;
    version = "0.6.13";
    src = pkgs.fetchurl {
                    url = "https://download.gnome.org/sources/libcroco/0.6/libcroco-0.6.13.tar.xz";
                    hash = "sha256-dn7CNK56poRpWzpzVUgiSIgTLgY/kttYV1m0IlcGIdQ=";
                  };
    deps = [ self.glib self.libxml2 self.pcre2 self.libffi self.libiconv self.zlib ];
    configureFlags = [ "--disable-Werror" "--disable-Bsymbolic" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libev = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libev";
    version = pkgs.libev.version;
    src = pkgs.libev.src;
    preConfigureExtra = ''
                    export ac_cv_func_poll=yes
                    export ac_cv_func_select=yes
                    export ac_cv_header_poll_h=yes
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libffi = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libffi";
    version = pkgs.libffiReal.version;
    src = pkgs.libffiReal.src;
    configureFlags = [
                    "--disable-docs"
                    "--disable-multi-os-directory"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libfontenc = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libfontenc";
    version = pkgs.libfontenc.version;
    src = pkgs.libfontenc.src;
    deps = [ pkgs.xorgproto self.zlib ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libgbm = callPackage ../../pkgs/x11/libgbm.nix {
    appleSdk = pkgs.appleSdk;
  };
  librsvg = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    guestPrefix = true;
    shared = true;
    pname = "puredarwin-librsvg";
    version = "2.40.21";
    src = pkgs.fetchurl {
                    url = "https://download.gnome.org/sources/librsvg/2.40/librsvg-2.40.21.tar.xz";
                    hash = "sha256-92KJBfHK2oTofisUiD7VfYCU3KMoHVvLJOzkJ56akro=";
                  };
    deps = [
                    self.glib self.gdkPixbuf self.cairo self.cairoGobject self.pango
                    self.libxml2 self.libcroco self.libpng self.freetype2 self.fontconfig
                    self.fribidi self.harfbuzz self.expat self.pcre2 self.libffi
                    self.libiconv self.zlib self.pixman
                  ];
    preConfigureExtra = ''
                    # libxml2 installs under include/libxml2/libxml, and the deps
                    # mapping only contributes the include/ level.
                    export CFLAGS="$CFLAGS -I${self.libxml2}/include/libxml2"
                    export CFLAGS="$CFLAGS -include libxml/parser.h"
                    export CFLAGS="$CFLAGS -Wno-incompatible-function-pointer-types"
                    export ac_cv_path_GDK_PIXBUF_QUERYLOADERS="$(command -v true)"
                  '';
    configureFlags = [
                    "--disable-introspection"
                    "--disable-tools"
                    "--enable-pixbuf-loader"
                    "--disable-Bsymbolic"
                  ];
    postInstallExtra = ''
                    nested=$(find "$out/nix" -type d -name loaders 2>/dev/null | head -1)
                    if [ -n "$nested" ]; then
                      mkdir -p "$out/lib/gdk-pixbuf-2.0/2.10.0/loaders"
                      cp -a "$nested"/. "$out/lib/gdk-pixbuf-2.0/2.10.0/loaders/"
                      rm -rf "$out/nix"
                    fi
                    for so in "$out"/lib/gdk-pixbuf-2.0/2.10.0/loaders/*.so; do
                      [ -e "$so" ] || continue
                      ${self.nativeMesonToolsDir}/bin/install_name_tool \
                        -change //lib/librsvg-2.2.dylib /lib/librsvg-2.2.dylib "$so"
                    done
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb";
    version = pkgs.libxcb.version;
    src = pkgs.libxcb.src;
    deps = [
                    pkgs.xorgproto
                    self.libXau
                    self.libXdmcp
                  ];
    nativeDeps = [
                    pkgs.python3
                    pkgs.xcb-proto
                  ];
    configureFlags = [
                    "--disable-devel-docs"
                  ];
    preConfigureExtra = ''
                    export PYTHONPATH="${pkgs.xcb-proto}/${pkgs.python3.sitePackages}:$PYTHONPATH"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-image = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-image";
    version = pkgs.libxcb-image.version;
    src = pkgs.libxcb-image.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util self.libxcb-render-util ];
    postPatchExtra = ''
                    sed -i 's/^SUBDIRS = image test/SUBDIRS = image/' Makefile.in
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-keysyms = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-keysyms";
    version = pkgs.libxcb-keysyms.version;
    src = pkgs.libxcb-keysyms.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-render-util = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-render-util";
    version = pkgs.libxcb-render-util.version;
    src = pkgs.libxcb-render-util.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcb-util = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-util";
    version = pkgs.libxcb-util.version;
    src = pkgs.libxcb-util.src;
    deps = [ pkgs.xorgproto self.libxcb ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcbcursor = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-cursor";
    version = pkgs.libxcb-cursor.version;
    src = pkgs.libxcb-cursor.src;
    deps = [
                    pkgs.xorgproto
                    self.libxcb
                    self.libxcb-util
                    self.libxcb-keysyms
                    self.libxcb-image
                    self.libxcb-render-util
                  ];
    nativeDeps = [ pkgs.m4 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxkbfile = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxkbfile";
    version = pkgs.libxkbfile.version;
    src = pkgs.libxkbfile.src;
    deps = [ pkgs.xorgproto self.libX11 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  pcre2 = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-pcre2";
    version = pkgs.pcre2.version;
    src = pkgs.pcre2.src;
    configureFlags = [
                    "--disable-pcre2-16"
                    "--disable-pcre2-32"
                    "--disable-jit"
                    "--disable-pcre2grep-jit"
                    "--disable-pcre2grep-callout"
                    "--disable-pcre2grep-callout-fork"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  pdsurface = callPackage ../../pkgs/x11/pdsurface.nix {
    appleSdk = pkgs.appleSdk;
  };
  startup-notification = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-startup-notification";
    version = pkgs.libstartup_notification.version;
    src = pkgs.libstartup_notification.src;
    deps = [ pkgs.xorgproto self.libX11 self.libxcb self.libxcb-util ];
    configureFlags = [
                    "--x-includes=${lib.getDev self.libX11}/include"
                    "--x-libraries=${self.libX11}/lib"
                  ];
    preConfigureExtra = ''
                    export lf_cv_sane_realloc=yes
                  '';
    postPatchExtra = ''
                    sed -i 's/^SUBDIRS=libsn test doc/SUBDIRS=libsn/' Makefile.in
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xcb-util-xrm = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xcb-util-xrm";
    version = pkgs.xcbutilxrm.version;
    src = pkgs.xcbutilxrm.src;
    deps = [ pkgs.xorgproto self.libX11 self.libxcb self.libxcb-util ];
    nativeDeps = [ pkgs.m4 pkgs.util-macros ];
    configureFlags = [
                    "--disable-devel-docs"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xcbWm = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libxcb-wm";
    version = pkgs.libxcb-wm.version;
    src = pkgs.libxcb-wm.src;
    deps = [ pkgs.xorgproto self.libxcb self.libxcb-util ];
    nativeDeps = [ pkgs.m4 ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xinit = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    guestPrefix = true;
    pname = "puredarwin-xinit";
    version = "1.4.4";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/xinit-1.4.4.tar.xz";
                    sha256 = "sha256-QKR8ehZMf5gc43h7Szf35BH7QyMdzeVD1wCUB12s/vk=";
                  };
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    preConfigureExtra = ''
                    export LIBS="-lX11 -lxcb -lXau -lXdmcp $LIBS"
                  '';
    configureFlags = [
                    "--with-xserver=/usr/bin/Xorg"
                    # launchd support here is the macOS org.x.startx plist machinery,
                    # which is unrelated to how PureDarwin starts X.
                    "--without-launchd"
                  ];
    postInstallExtra = ''
                    rm -f "$out/bin/startx"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xkbcommon = callPackage ../../pkgs/x11/xkbcommon.nix {
    xkeyboard-config = self.xkeyboardConfig;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xrandr = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xrandr";
    version = "1.5.4";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/xrandr-1.5.4.tar.xz";
                    hash = "sha256-LK/MsqrySRpAaGdhF6DU+QqzB3JLlv/8VM0dqVN3lAA=";
                  };
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXrandr
                    self.libXrender
                    self.libXext
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    preConfigureExtra = ''
                    export LIBS="-lXrandr -lXrender -lXext -lX11 -lxcb -lXau -lXdmcp $LIBS"
                  '';
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xvfbFonts = callPackage ../../pkgs/x11/xvfb-fonts.nix { };
  xvfbLibXinerama = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXinerama";
    version = pkgs.libXinerama.version;
    src = pkgs.libXinerama.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xvfbLibXpresent = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXpresent";
    version = pkgs.libXpresent.version;
    src = pkgs.libXpresent.src;
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXext
                    self.libXfixes
                    self.libXrandr
                    self.libXrender
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xvfbLibXxf86vm = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libXxf86vm";
    version = pkgs.libXxf86vm.version;
    src = pkgs.libXxf86vm.src;
    deps = [ pkgs.xorgproto self.libX11 self.libXext ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xwayland = callPackage ../../pkgs/x11/xwayland.nix {
    xwayland = pkgs.xwayland;
    xorgproto = pkgs.xorgproto;
    xtrans = pkgs.xtrans;
    xlib = self.libX11;
    xcb = self.libxcb;
    xvfbZlib = self.zlib;
    mesaGlHeaders = pkgs.mesa-gl-headers;
    mesa = self.mesaBuild;
    appleSdk = pkgs.appleSdk;
      meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  cursorTheme = callPackage ../../pkgs/x11/cursor-theme.nix {
    inherit (pkgs) vanilla-dmz;
  };
  dmenu = callPackage ../../pkgs/x11/dmenu.nix {
    inherit (pkgs) dmenu;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  fontconfig = callPackage ../../pkgs/x11/fontconfig.nix {
    inherit (pkgs) fontconfig;
    nativeMesonTools = self.nativeMesonToolsDir;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  freetype2 = callPackage ../../pkgs/x11/xvfb-freetype.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) zlib freetype;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  i3 = callPackage ../../pkgs/x11/i3.nix {
    inherit (pkgs) i3;
    inherit (pkgs) xorgproto;
    libxcb-wm = self.xcbWm;
    libxcb-cursor = self.libxcbcursor;
    freetype = self.freetype2;
    appleSdk = pkgs.appleSdk;
    bash = pkgs.bash;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
    perl = pkgs.perl;
  };
  libdrm = callPackage ../../pkgs/x11/libdrm.nix {
    puredarwinSource = ../../../src/Libraries/libdrm;
    src = pkgs.libdrm.src;
    inherit (pkgs) meson ninja pkg-config python3;
    appleSdk = pkgs.appleSdk;
  };
  libgcrypt = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libgcrypt";
    inherit (pkgs.libgcrypt) version src;
    deps = [ self.libgpg-error ];
    configureFlags = [
                    "--disable-doc"
                    "--disable-tests"
                    "--disable-asm"
                    "--with-libgpg-error-prefix=${self.libgpg-error}"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libgpg-error = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libgpg-error";
    inherit (pkgs.libgpg-error) version src;
    postPatchExtra = ''
                    cp src/syscfg/lock-obj-pub.x86_64-apple-darwin.h \
                       src/syscfg/lock-obj-pub.darwin20.4.h
                  '';
    preConfigureExtra = ''
                    export CFLAGS="$CFLAGS -include sys/stat.h"
                  '';
    configureFlags = [
                    "--disable-nls"
                    "--disable-doc"
                    "--disable-tests"
                    "--disable-languages"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libpsl = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libpsl";
    inherit (pkgs.libpsl) version;
    src = pkgs.runCommand "libpsl-src-${pkgs.libpsl.version}" { nativeBuildInputs = [ pkgs.lzip ]; } ''
                    lzip -dc ${pkgs.libpsl.src} | tar -x
                    mkdir -p $out
                    cp -R libpsl-*/. $out/
                    chmod -R u+w $out
                  '';
    nativeDeps = [ pkgs.python3 ];
    configureFlags = [ "--disable-runtime" "--enable-builtin" "--with-psl-file=${pkgs.publicsuffix-list}/share/publicsuffix/public_suffix_list.dat" "--disable-man" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libtasn1 = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-libtasn1";
    inherit (pkgs.libtasn1) version src;
    configureFlags = [ "--disable-doc" "--disable-gtk-doc" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  libxcvt = callPackage ../../pkgs/x11/xvfb-libxcvt.nix {
    inherit (pkgs) libxcvt;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  nghttp2 = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-nghttp2";
    inherit (pkgs.nghttp2) version src;
    configureFlags = [ "--enable-lib-only" "--disable-python-bindings" ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  pixman = callPackage ../../pkgs/x11/xvfb-pixman.nix {
    inherit (pkgs) pixman;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  sqlite = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-sqlite";
    inherit (pkgs.sqlite) version;
    src = pkgs.runCommand "sqlite-src-${pkgs.sqlite.version}" { nativeBuildInputs = [ pkgs.unzip ]; } ''
                    unzip -q ${pkgs.sqlite.src}
                    mkdir -p $out
                    cp -R sqlite-src-*/. $out/
                    chmod -R u+w $out
                  '';
    configureFlags = [ "--disable-readline" "--disable-editline" ];
    deps = [ self.zlib ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xcalc = callPackage ../../pkgs/x11/xcalc.nix {
    xcalc = pkgs.xcalc;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xclock = callPackage ../../pkgs/x11/xclock.nix {
    xclock = pkgs.xclock;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gettext = pkgs.gettext;
    gnumake = pkgs.gnumake;
  };
  xeyes = callPackage ../../pkgs/x11/xeyes.nix {
    xeyes = pkgs.xeyes;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xkbcomp = callPackage ../../pkgs/x11/xvfb-xkbcomp.nix {
    inherit (pkgs) xkbcomp xorgproto;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xmessage = callPackage ../../pkgs/x11/xmessage.nix {
    xmessage = pkgs.xmessage;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xorg = callPackage ../../pkgs/x11/xorg.nix {
    xorg-server = pkgs.xorg-server;
    xvfbZlib = self.zlib;
    inherit (pkgs) xorgproto xtrans;
    libXdmcp = pkgs.libxdmcp;
    mesa = self.mesaBuild;
    mesaGlHeaders = pkgs.mesa-gl-headers;
    glHeaders = pkgs.libglvnd.dev;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  xrdb = callPackage ../../pkgs/x11/xorg-cross-lib.nix {
    pname = "puredarwin-xrdb";
    version = "1.2.3";
    src = pkgs.fetchurl {
                    url = "https://www.x.org/releases/individual/app/xrdb-1.2.3.tar.xz";
                    sha256 = "sha256-yI9WAkMnjIls5PySrlpForUFoxb/pCf+VbAuXVkUxOQ=";
                  };
    deps = [
                    pkgs.xorgproto
                    self.libX11
                    self.libXmu
                    self.libXt
                    self.libXext
                    self.libSM
                    self.libICE
                    self.libxcb
                    self.libXau
                    self.libXdmcp
                  ];
    preConfigureExtra = ''
                    export LIBS="-lXmu -lXt -lXext -lX11 -lxcb -lXau -lXdmcp -lSM -lICE $LIBS"
                  '';
    configureFlags = [
                    "--with-cpp=/usr/bin/cpp,/bin/cpp"
                  ];
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  xterm = callPackage ../../pkgs/x11/xterm.nix {
    xterm = pkgs.xterm;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  xvfb = callPackage ../../pkgs/x11/xvfb.nix {
    xorg-server = pkgs.xorg-server;
    xvfbZlib = self.zlib;
    inherit (pkgs) xorgproto xtrans;
    libXdmcp = pkgs.libxdmcp;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  zlib = callPackage ../../pkgs/x11/xvfb-zlib.nix {
    inherit (pkgs) zlib;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  libdrmAmdgpu = self.libdrm.override { amdgpu = true; nouveau = true; radeon = true; };
  librsvgNox = self.librsvg.override {
                deps = [
                  self.glib self.gdkPixbuf self.cairoNox self.cairoGobjectNoxBuild self.pangoNoxBuild
                  self.libxml2 self.libcroco self.libpng self.freetype2 self.fontconfig
                  self.fribidi self.harfbuzzNoxBuild self.expat self.pcre2 self.libffi
                  self.libiconv self.zlib self.pixman
                ];
              };
  xkbcommonNox = self.xkbcommon.override {
                withX11 = false;
                libxcb = null; libXau = null; libXdmcp = null;
              };
  libX11SharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libX11";
              inherit (pkgs.libX11) version src;
              deps = [ pkgs.xorgproto pkgs.xtrans self.libxcbSharedBuild self.libXauSharedBuild self.libXdmcpSharedBuild ];
              configureFlags = [ "--disable-specs" "--enable-xlocaledir" ];
            };
  libXauSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXau";
              inherit (pkgs.libXau) version src;
              deps = [ pkgs.xorgproto ];
            };
  libXcursorSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXcursor";
              inherit (pkgs.libXcursor) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXrenderSharedBuild self.libXfixesSharedBuild ];
            };
  libXdmcpSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXdmcp";
              inherit (pkgs.libXdmcp) version src;
              deps = [ pkgs.xorgproto ];
            };
  libXextSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXext";
              inherit (pkgs.libXext) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXauSharedBuild ];
            };
  libXfixesSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXfixes";
              inherit (pkgs.libXfixes) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild ];
            };
  libXiSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXi";
              inherit (pkgs.libXi) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild self.libXfixesSharedBuild ];
            };
  libXrandrSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXrandr";
              inherit (pkgs.libXrandr) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild self.libXrenderSharedBuild ];
            };
  libXrenderSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libXrender";
              inherit (pkgs.libXrender) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild ];
            };
  libXxf86vm = self.mkSharedXorgLib {
              pname = "puredarwin-libXxf86vm";
              inherit (pkgs.libXxf86vm) version src;
              deps = [ pkgs.xorgproto self.libX11SharedBuild self.libXextSharedBuild ];
            };
  libxcbSharedBuild = self.mkSharedXorgLib {
              pname = "puredarwin-libxcb";
              inherit (pkgs.libxcb) version src;
              deps = [ pkgs.xorgproto self.libXauSharedBuild self.libXdmcpSharedBuild ];
              nativeDeps = [ pkgs.python3 pkgs.xcb-proto ];
              configureFlags = [ "--disable-devel-docs" ];
              preConfigureExtra = ''
                export PYTHONPATH="${pkgs.xcb-proto}/${pkgs.python3.sitePackages}:$PYTHONPATH"
              '';
            };
  libxshmfence = self.mkSharedXorgLib {
              pname = "puredarwin-libxshmfence";
              inherit (pkgs.libxshmfence) version src;
              deps = [ pkgs.xorgproto ];
              # the fence of Linux's layout on shared ulocks: a Linux X server triggers it with a futex
              postPatchExtra = ''
                cp ${../../pkgs/x11/xshmfence_ulock.h} src/xshmfence_pthread.h
                cp src/xshmfence_futex.c src/xshmfence_pthread.c
              '';
              configureFlags = [ "--with-shared-memory-dir=/tmp" ];
            };
  xkeyboardConfig = pkgs.runCommand "puredarwin-xkeyboard-config" { meta.license = pkgs.xkeyboard_config.meta.license; } ''
                mkdir -p "$out/usr/share"
                cp -a ${pkgs.xkeyboard_config}/share/X11 "$out/usr/share/X11"
                chmod -R u+w "$out/usr/share/X11"
                cp -a ${pkgs.xkeyboard_config}/share/xkeyboard-config-2 "$out/usr/share/xkeyboard-config-2"
                chmod -R u+w "$out/usr/share/xkeyboard-config-2"
                if [ -L "$out/usr/share/X11/xkb" ]; then
                  rm "$out/usr/share/X11/xkb"
                  cp -a "$out/usr/share/xkeyboard-config-2" "$out/usr/share/X11/xkb"
                  chmod -R u+w "$out/usr/share/X11/xkb"
                fi
              '';
  # libX11's locale data, under libX11's own licence
  xlibLocale = pkgs.runCommand "puredarwin-libx11-locale" { meta.license = pkgs.libX11.meta.license; } ''
                mkdir -p "$out/usr/share/X11"
                cp -a ${pkgs.libX11}/share/X11/locale "$out/usr/share/X11/locale"
                chmod -R u+w "$out/usr/share/X11/locale"
              '';
}
