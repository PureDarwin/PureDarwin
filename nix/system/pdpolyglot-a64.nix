# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pdpolyglot-a64.nix - PDPolyglot's arm64-on-x86_64 direction: the a64x runtime with its arm64 root, and
# image-minimal-pdpolyglot-a64, the minimal x86_64 image that carries it.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) arm64 arm64CrossToolchain darwinCrossToolchain lib linuxPackages nativeLd pd pkgs;
  pdX86 = pd.x86_64;
  pdArm64 = arm64.pdArm64;
  pdpolyglotA64 = pkgs.callPackage ../pkgs/apps/pdpolyglot-a64.nix {
    inherit arm64CrossToolchain darwinCrossToolchain nativeLd;
    inherit (pdX86) libSystem libcxxDylib libcxxabiDylib;
    appleSdk = pkgs.appleSdk;
    arm64LibSystem = pdArm64.libSystem;
    # what the probes and CoreFoundation tools load: libc++, libobjc (libxpc), ICU and CoreFoundation
    arm64Libraries = [ pdArm64.libcxxDylib pdArm64.libcxxabiDylib pdArm64.libobjc pdArm64.icu pdArm64.corefoundation pdArm64.foundation ];
    arm64TestLibraries = { objc = pdArm64.libobjc; inherit (pdArm64) corefoundation foundation; };
    x86TestLibraries = { objc = pdX86.libobjc; inherit (pdX86) corefoundation foundation; };
    arm64TestPrograms = [ "${pdArm64.toybox}/bin/toybox" "${pdArm64.plutil}/usr/bin/plutil" ];
    x86TestPrograms = [ "${pdX86.toybox}/bin/toybox" "${pdX86.plutil}/usr/bin/plutil" ];
  };
  # stands in for an arm64 Mesa, so none has to be built
  pdpolyglotGL = pkgs.callPackage ../pkgs/apps/pdpolyglot-gl.nix {
    inherit arm64CrossToolchain nativeLd;
    inherit (pdArm64) mesaHeaders;
    appleSdk = pkgs.appleSdk;
    arm64LibSystem = pdArm64.libSystem;
  };
  swiftFrameworksA64 = pdArm64.swiftFrameworks.override { mesa = pdpolyglotGL; glu = pdpolyglotGL; };
  # with AppKit, what it loads and the frameworks and Swift runtime other apps ask for
  pdpolyglotA64Desktop = pdpolyglotA64.override (old: {
    arm64Libraries = old.arm64Libraries ++ [
      pdpolyglotGL
      pdArm64.appFrameworks
      pdArm64.appkit
      pdArm64.applicationservices
      pdArm64.audiotoolbox
      pdArm64.cairoNox
      pdArm64.carbon
      pdArm64.cocoa
      pdArm64.coredata
      pdArm64.coregraphics
      pdArm64.coreservices
      pdArm64.coretext
      pdArm64.corevideo
      (pdArm64.cryptokit.override (c: lib.optionalAttrs (c ? swiftFrameworks) { swiftFrameworks = swiftFrameworksA64; }))
      pdArm64.diskArbitration
      pdArm64.expat
      pdArm64.fontconfig
      pdArm64.freetype2
      pdArm64.fribidi
      pdArm64.glib
      pdArm64.harfbuzzNox
      pdArm64.iokit
      pdArm64.kerberos
      pdArm64.iosurface
      pdArm64.libbz2Dylib
      pdArm64.libcryptoDylib
      pdArm64.libcurl
      pdArm64.libeditDylib
      pdArm64.libexpatDylib
      pdArm64.libexsltDylib
      pdArm64.libffiDylib
      pdArm64.libformDylib
      pdArm64.liblzmaDylib
      pdArm64.libmobilegestalt
      pdArm64.libncursesDylib
      pdArm64.libpanelDylib
      pdArm64.libpcapDylib
      pdArm64.libpcreDylib
      pdArm64.libffi
      pdArm64.libiconv
      pdArm64.libjpeg
      pdArm64.libpng
      pdArm64.libsandbox
      pdArm64.libsqlite3Dylib
      pdArm64.libsslDylib
      pdArm64.libutilDylib
      pdArm64.libxarDylib
      pdArm64.libxml2
      pdArm64.libxml2Dylib
      pdArm64.libxsltDylib
      pdArm64.libzDylib
      pdArm64.onyx2d
      pdArm64.openglFrameworkNox
      pdArm64.pcre2
      pdArm64.pixman
      pdArm64.quartzcore
      pdArm64.security
      pdArm64.swiftFoundation
      pdArm64.swiftFoundationOverlay
      swiftFrameworksA64
      pdArm64.swiftRuntime
      pdArm64.swiftSupplemental
      pdArm64.swiftSystem
      pdArm64.systemConfiguration
      pdArm64.tcl
      pdArm64.wayland
      pdArm64.windowserver
      pdArm64.xkbcommonNox
      pdArm64.zlib
      # last, its CoreFoundation, CoreData and CoreGraphics take the place of the plain ones
      (pdArm64.framework-compat.override { swiftFrameworks = swiftFrameworksA64; })
    ];
    arm64TestApps = [ (pdArm64.calculator.override { mesa = pdpolyglotGL; }) ];
  });
in
{
  pdpolyglotA64Packages = {
    pdpolyglot-a64 = pdpolyglotA64;
    pdpolyglot-a64-desktop = pdpolyglotA64Desktop;
    pdpolyglot-gl = pdpolyglotGL;
    image-minimal-pdpolyglot-a64 = linuxPackages.image-driver-test.override (old: {
      extraPackages = old.extraPackages ++ [ pdpolyglotA64 ];
      imageFileName = "puredarwin-minimal-pdpolyglot-a64.img";
      rootMB = 640;
    });
  };
}
