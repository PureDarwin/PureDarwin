# apps.nix - applications, Ladybird and its dependencies, a part of packages.nix
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage, ladybirdDeps, ladybirdExtraDeps, ... }:

{
  calculator = callPackage ../../pkgs/apps/calculator.nix {
    src = ../../../src/Userspace/Argon/Calculator;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
  };
  camtest = callPackage ../../pkgs/apps/camtest.nix {
    src = ../../../src/Tools/camtest;
    appleSdk = pkgs.appleSdk;
  };
  cg-screen-demo = callPackage ../../pkgs/apps/cg-screen-demo.nix {
    src = ../../../src/Userspace/Tests/cg-screen-demo;
    appleSdk = pkgs.appleSdk;
  };
  dock = callPackage ../../pkgs/apps/dock.nix {
    librsvg = pkgs.librsvg;
    desktopPictures = pkgs.callPackage ../../pkgs/apps/desktop-pictures.nix { };
    libjpeg = pkgs.libjpeg;
    src = ../../../src/Userspace/Argon/Dock;
    appleSdk = pkgs.appleSdk;
  };
  dxvk = callPackage ../../pkgs/apps/dxvk.nix {
    dxvk = if pkgs.stdenv.hostPlatform.isx86 then pkgs.dxvk else pkgs.pkgsCross.gnu64.dxvk;
  };
  fastfetch = callPackage ../../pkgs/apps/fastfetch.nix {
    fastfetch = pkgs.fastfetch;
    openglFramework = self.openglFrameworkBuild;
    glu = self.gluBuild;
    libX11 = self.libX11SharedBuild;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    mesa = self.mesaBuild;
    appleSdk = pkgs.appleSdk;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  fex-wow64 = callPackage ../../pkgs/apps/fex-wow64.nix {
    mingwAarch64Cc = self.mingwAarch64.cc;
    mingwAarch64Pthreads = self.mingwAarch64.pthreads;
    mingwArm64ecSysroot = self.mingwAarch64.arm64ecSysroot;
      cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  finder = callPackage ../../pkgs/apps/finder.nix {
    librsvg = pkgs.librsvg;
    src = ../../../src/Userspace/Argon/Finder;
    appleSdk = pkgs.appleSdk;
  };
  appinstall = callPackage ../../pkgs/apps/appinstall.nix {
    src = ../../../src/Userspace/Argon/AppInstall;
    appleSdk = pkgs.appleSdk;
    fetchFromGitHub = pkgs.fetchFromGitHub;
  };
  installer = callPackage ../../pkgs/apps/installer.nix {
    src = ../../../src/Userspace/Argon/Installer;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
  };
  # pdaccounts.c as /usr/lib/libpdaccounts.dylib, the dslocal password check sshd shares with loginwindow
  libpdaccounts = callPackage ../../pkgs/apps/libpdaccounts.nix {
    src = ../../../src/Userspace/Argon/loginwindow;
    appleSdk = pkgs.appleSdk;
  };
  accountTools = callPackage ../../pkgs/apps/account-tools.nix {
    src = lib.fileset.toSource {
      root = ../../../src/Userspace/Argon/loginwindow;
      fileset = lib.fileset.unions (map (f: ../../../src/Userspace/Argon/loginwindow + "/${f}") [
        "pdaccounts.c" "pdaccounts.h" "pdaccounts_client.c" "pdaccounts_client.h" "dsuser.c" "dscl.c" "dseditgroup.c"
        "pdaccountsd.c" "org.puredarwin.pdaccountsd.plist"
      ]);
    };
    appleSdk = pkgs.appleSdk;
  };
  loginwindow = callPackage ../../pkgs/apps/loginwindow.nix {
    src = ../../../src/Userspace/Argon/loginwindow;
    appleSdk = pkgs.appleSdk;
  };
  # the fingerprint service and its reader backends, tested on the build host
  fingerprintd = callPackage ../../pkgs/apps/fingerprintd.nix {
    src = ../../../src/Userspace/Daemons/fingerprintd;
    appleSdk = pkgs.appleSdk;
    ldid = pkgs.ldid;
    openssl = pkgs.openssl;
    clang = pkgs.clang;
  };
  menubar = callPackage ../../pkgs/apps/menubar.nix {
    librsvg = pkgs.librsvg;
    src = ../../../src/Userspace/Argon/MenuBar;
    appleSdk = pkgs.appleSdk;
  };
  minibrowser-app = callPackage ../../pkgs/apps/minibrowser-app.nix { };
  # the PureDarwin Xmas theme, an archive installed by hand into /Library/Themes, in no image
  xmasTheme = pkgs.callPackage ../../pkgs/apps/xmas-theme.nix { };
  pddecor = callPackage ../../pkgs/apps/pddecor.nix {
    waylandScanner = pkgs.wayland-scanner;
    src = ../../../src/Userspace/Argon/pddecor;
    protocol = ../../../src/ThirdParty/neuswc/protocol/pd-decoration-v1.xml;
    appleSdk = pkgs.appleSdk;
  };
  displaymode = callPackage ../../pkgs/apps/displaymode.nix {
    src = ../../../src/Userspace/CLI/System/displaymode;
    appleSdk = pkgs.appleSdk;
  };
  pdres = callPackage ../../pkgs/apps/pdres.nix {
    src = ../../../src/Userspace/CLI/System/pdres;
    appleSdk = pkgs.appleSdk;
  };
  settings = callPackage ../../pkgs/apps/settings.nix {
    librsvg = pkgs.librsvg;
    src = ../../../src/Userspace/Argon/Settings;
    appleSdk = pkgs.appleSdk;
  };
  system-information = callPackage ../../pkgs/apps/system-information.nix {
    src = ../../../src/Userspace/Argon/SystemInformation;
    appleSdk = pkgs.appleSdk;
  };
  terminal = callPackage ../../pkgs/apps/terminal.nix {
    src = ../../../src/Userspace/Argon/Terminal;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
  };
  uigallery = callPackage ../../pkgs/apps/uigallery.nix {
    src = ../../../src/Tools/uigallery;
    appleSdk = pkgs.appleSdk;
  };
  winetricks = callPackage ../../pkgs/apps/winetricks.nix {
    winetricks = pkgs.winetricks;
  };
  dillo = callPackage ../../pkgs/apps/dillo.nix {
    inherit (pkgs) dillo util-macros;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gettext = pkgs.gettext;
    gnumake = pkgs.gnumake;
  };
  fltk = callPackage ../../pkgs/apps/fltk.nix {
    inherit (pkgs) fltk_1_3 util-macros;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gettext = pkgs.gettext;
    gnumake = pkgs.gnumake;
  };
  jsonc = callPackage ../../pkgs/apps/json-c.nix {
    src = pkgs.json_c.src;
    inherit (pkgs) cmake ninja pkg-config;
    appleSdk = pkgs.appleSdk;
  };
  ladybird-simdjson = ladybirdDeps.simdjson;
  ladybird-simdutf = ladybirdDeps.simdutf;
  ladybird-fast-float = ladybirdDeps."fast-float";
  ladybird-zmij = ladybirdDeps.zmij;
  ladybird-wuffs = ladybirdDeps.wuffs;
  ladybird-llvm-libc = ladybirdDeps."llvm-libc";
  ladybird-pdfjs = ladybirdDeps.pdfjs;
  ladybird-mimalloc = ladybirdDeps.mimalloc;
  ladybird-brotli = ladybirdDeps.brotli;
  ladybird-zstd = ladybirdDeps.zstd;
  ladybird-tiff = ladybirdDeps.tiff;
  ladybird-libyuv = ladybirdDeps.libyuv;
  ladybird-opus = ladybirdDeps.opus;
  ladybird-dav1d = ladybirdDeps.dav1d;
  ladybird-libavif = ladybirdDeps.libavif;
  ladybird-icu78 = ladybirdDeps.icu78;
  ladybird-libwebp = ladybirdDeps.libwebp;
  ladybird-harfbuzz = ladybirdDeps.harfbuzz;
  ladybird-rust = callPackage ../../pkgs/ladybird/rust-darwin.nix { inherit pkgs; };
  ladybird-sdl3 = ladybirdExtraDeps.sdl3;
  ladybird-curl = ladybirdExtraDeps.curl;
  ladybird-ffmpeg = ladybirdExtraDeps.ffmpeg-ladybird;
  ladybird-angle = callPackage ../../pkgs/ladybird/angle.nix { inherit pkgs; appkit = self.appkit-sdk; };
  ladybird-skia = callPackage ../../pkgs/ladybird/skia.nix { inherit pkgs ladybirdDeps; appkit = self.appkit-sdk; };
  ladybird-qtbase = callPackage ../../pkgs/ladybird/qt6.nix { inherit pkgs ladybirdDeps; appkit = self.appkit-sdk; };
  ladybird = callPackage ../../pkgs/ladybird/default.nix { inherit pkgs ladybirdDeps ladybirdExtraDeps; openssl = self.opensslThreads; appkit = self.appkit-sdk; };
  # Ladybird.app in /Applications, the default browser of the desktop images
  ladybird-app = pkgs.runCommand "puredarwin-ladybird-app" {
    meta.license = lib.licenses.bsd2;
    # Ladybird and the Qt, ANGLE and Skia it carries, for the image's licences and sources
    passthru.licenceComponents = [ self.ladybird self.ladybird-qtbase ];
  } ''
    mkdir -p $out/Applications
    cp -a ${self.ladybird}/bundle/Ladybird.app $out/Applications/
    chmod -R u+w $out/Applications/Ladybird.app
    # the cross build makes an empty app_icon.icns without iconutil, the Dock and Finder take AppIcon.png first
    cp ${self.ladybird.src}/UI/Icons/macos/app_icon.iconset/icon_512x512.png $out/Applications/Ladybird.app/Contents/Resources/AppIcon.png
  '';
  # the minimal built-in browser, compiled against the same libraries webkitgtk was
  web = callPackage ../../pkgs/apps/web.nix {
    src = ../../../src/Userspace/Argon/Web;
    icon = ../../../src/Userspace/Argon/Dock/Resources/web.svg;
    webkitgtk = self.webkitgtk;
    deps = self.webkitgtk.buildInputs;
    appleSdk = pkgs.appleSdk;
    librsvg = pkgs.librsvg;
    inherit (pkgs) pkg-config;
  };
  webkitgtk = callPackage ../../pkgs/apps/webkitgtk.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    libxml2Native = pkgs.libxml2;
    inherit (pkgs) cmake ninja pkg-config python3 perl ruby gperf unifdef;
    webkitgtk = pkgs.webkitgtk_6_0;
    mesa = self.mesaBuild;
    deps = [
                    self.glib self.pcre2 self.libffi self.zlib self.libiconv
                    self.cairo self.cairoGobject self.pixman
                    self.pango self.fribidi self.harfbuzz self.freetype2
                    self.fontconfig self.expat
                    self.gdkPixbuf self.libepoxy self.atspi2Core self.dbus self.libpng
                    self.gtk3 self.icu self.libxml2
                    self.libsoup self.sqlite self.libpsl self.nghttp2
                    self.libgcrypt self.libgpg-error self.libtasn1 self.libjpeg self.libwebp
                    self.wayland self.waylandProtocols self.xkbcommon self.mesaBuild
                    self.libX11 self.libxcb self.libXau self.libXdmcp
                    self.libXext self.libXrender self.libXfixes
                    self.libXcomposite self.libXdamage
                    pkgs.xorgproto
                  ];
    appleSdk = pkgs.appleSdk;
  };
  wine = callPackage ../../pkgs/apps/wine.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    linkStubs = self.frameworkLinkStubs;
    metalObjc = self.frameworkStubs.metalObjc;
    inherit (pkgs) perl;
    mingwGcc = pkgs.pkgsCross.mingwW64.buildPackages.gcc;
    mingwBintools = pkgs.pkgsCross.mingwW64.buildPackages.bintools;
    mingwGcc32 = pkgs.pkgsCross.mingw32.buildPackages.gcc;
    mingwBintools32 = pkgs.pkgsCross.mingw32.buildPackages.bintools;
    inherit (pkgs) python3;
    wine = pkgs.wine64;
    inherit (pkgs) xorgproto flex bison;
    libX11 = self.libX11SharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    libXext = self.libXextSharedBuild;
    libXrender = self.libXrenderSharedBuild;
    libXfixes = self.libXfixesSharedBuild;
    libXi = self.libXiSharedBuild;
    libXcursor = self.libXcursorSharedBuild;
    libXrandr = self.libXrandrSharedBuild;
    freetype = self.freetype2;
    mesa = self.mesaBuild;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  wineTools = callPackage ../../pkgs/apps/wine-tools.nix {
    wine = pkgs.wine64;
    inherit (pkgs) flex bison freetype;
    peCc = if pkgs.stdenv.buildPlatform.isAarch then self.mingwAarch64.cc else null;
    gnumake = pkgs.gnumake;
  };
  fastfetchNox = self.fastfetch.override {
                withX11 = false;
                mesa = self.mesaNox;
                glu = self.gluNox;
                openglFramework = self.openglFrameworkNox;
                libX11 = null; libXext = null; libxcb = null;
                libXau = null; libXdmcp = null;
              };
  sdl2 = callPackage ../../pkgs/apps/sdl2.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    appleSdk = pkgs.appleSdk;
    xkbcommon = self.xkbcommonNox;
    mesa = self.mesaNox;
    inherit (pkgs) fetchFromGitHub cmake ninja pkg-config;
  };
  ffmpeg = callPackage ../../pkgs/apps/ffmpeg.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    appleSdk = pkgs.appleSdk;
    libdrm = self.libdrmAmdgpu;
    vulkanHeaders = pkgs.vulkan-headers;
    src = pkgs.ffmpeg.src;
    version = pkgs.ffmpeg.version;
    inherit (pkgs) pkg-config nasm gnumake perl;
  };
  activity = self.utilityApp { appName = "Activity"; appDir = "Activity"; installDir = "Applications/Utilities"; iconSvg = "activity.svg"; description = "PureDarwin Activity: processes, cores and memory"; };
  disks = self.utilityApp { appName = "Disks"; appDir = "Disks"; installDir = "Applications/Utilities"; iconSvg = "disks.svg"; description = "PureDarwin Disks: drives, partitions and volumes"; };
  iconThemes = pkgs.runCommand "puredarwin-icon-themes" { meta.license = lib.flatten [ pkgs.hicolor-icon-theme.meta.license pkgs.adwaita-icon-theme.meta.license ]; } ''
                mkdir -p "$out/share/icons"
                cp -a ${pkgs.hicolor-icon-theme}/share/icons/hicolor "$out/share/icons/"
                cp -a ${pkgs.adwaita-icon-theme}/share/icons/Adwaita "$out/share/icons/"
                chmod -R u+w "$out/share/icons"
              '';
  logs = self.utilityApp { appName = "Logs"; appDir = "Logs"; installDir = "Applications/Utilities"; iconSvg = "logs.svg"; description = "PureDarwin Logs: the kernel buffer and /var/log, followed live"; };
  screenshot = self.utilityApp { appName = "Screenshot"; appDir = "Screenshot"; installDir = "Applications/Utilities"; iconSvg = "screenshot.svg"; description = "PureDarwin Screenshot: capture the screen or a selection"; };
  text-editor = self.utilityApp { appName = "Text Editor"; appDir = "TextEditor"; iconSvg = "texteditor.svg"; description = "PureDarwin Text Editor: plain text documents"; };
}
