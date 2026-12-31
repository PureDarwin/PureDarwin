# base.nix - the base system: libSystem, shells, the userland, toolchain pieces and their libraries, a part of packages.nix
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage, ... }:

{
  ncurses = callPackage ../../pkgs/base/ncurses.nix {
    ncurses = pkgs.ncurses;
    appleSdk = pkgs.appleSdk;
  };
  libiconv = callPackage ../../pkgs/base/libiconv.nix {
    libiconvReal = pkgs.libiconvReal;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  zsh = callPackage ../../pkgs/base/zsh.nix {
    zsh = pkgs.zsh;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  bash = callPackage ../../pkgs/base/bash.nix {
    bash = pkgs.bash;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
    gnumake = pkgs.gnumake;
  };
  fluidSoundfont = callPackage ../../pkgs/base/fluid-soundfont.nix { };
  autoconf = callPackage ../../pkgs/base/autoconf.nix {
    autoconf = pkgs.autoconf;
    perl = pkgs.perl;
  };
  bison = callPackage ../../pkgs/base/bison.nix {
    bison = pkgs.bison;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  bmake = callPackage ../../pkgs/base/bmake.nix {
    bmake = pkgs.bmake;
    appleSdk = pkgs.appleSdk;
  };
  bsdtar = callPackage ../../pkgs/base/bsdtar.nix {
    libarchive = pkgs.libarchive;
    inherit (pkgs) cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  bzip2 = callPackage ../../pkgs/base/bzip2.nix {
    bzip2 = pkgs.bzip2;
    appleSdk = pkgs.appleSdk;
  };
  libbz2Dylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libbz2-dylib";
    inherit (pkgs.bzip2) version;
    static = self.bzip2;
    archive = "libbz2.a";
    installName = "/usr/lib/libbz2.1.0.dylib";
    currentVersion = "1.0.8";
    links = [ "libbz2.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libexpatDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libexpat-dylib";
    version = pkgs.expat.version;
    static = self.expatExported;
    archive = "libexpat.a";
    installName = "/usr/lib/libexpat.1.dylib";
    compatVersion = "7.0.0";
    currentVersion = "8.0.0";
    links = [ "libexpat.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libaprDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libapr-dylib";
    version = pkgs.apr.version;
    static = self.apr;
    archive = "libapr-1.a";
    installName = "/usr/lib/libapr-1.0.dylib";
    compatVersion = "5.0.0";
    currentVersion = "5.7.0";
    links = [ "libapr-1.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libaprutilDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libaprutil-dylib";
    version = pkgs.aprutil.version;
    static = self.aprutil;
    archive = "libaprutil-1.a";
    installName = "/usr/lib/libaprutil-1.0.dylib";
    compatVersion = "4.0.0";
    currentVersion = "4.6.0";
    links = [ "libaprutil-1.dylib" ];
    needs = [
      { dir = "${self.libaprDylib}/usr/lib"; name = "apr-1.0"; }
      { dir = "${self.libexpatDylib}/usr/lib"; name = "expat.1"; }
    ];
    appleSdk = pkgs.appleSdk;
  };
  libsqlite3Dylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libsqlite3-dylib";
    version = pkgs.sqlite.version;
    static = self.sqlite;
    archive = "libsqlite3.a";
    installName = "/usr/lib/libsqlite3.dylib";
    compatVersion = "9.0.0";
    currentVersion = "9.6.0";
    links = [  ];
    appleSdk = pkgs.appleSdk;
  };
  libffiDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libffi-dylib";
    version = pkgs.libffiReal.version;
    static = self.libffi;
    archive = "libffi.a";
    installName = "/usr/lib/libffi.dylib";
    compatVersion = "1.0.0";
    currentVersion = "1.0.0";
    links = [  ];
    appleSdk = pkgs.appleSdk;
  };
  libncursesDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libncurses-dylib";
    version = pkgs.ncurses.version;
    static = self.ncurses;
    archive = "libncursesw.a";
    installName = "/usr/lib/libncurses.5.4.dylib";
    compatVersion = "5.4.0";
    currentVersion = "5.4.0";
    links = [ "libncurses.dylib" ];
    aliasSuffix = "$NCURSES60";
    appleSdk = pkgs.appleSdk;
  };
  libpanelDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libpanel-dylib";
    version = pkgs.ncurses.version;
    static = self.ncurses;
    archive = "libpanelw.a";
    installName = "/usr/lib/libpanel.5.4.dylib";
    compatVersion = "5.4.0";
    currentVersion = "5.4.0";
    links = [ "libpanel.dylib" ];
    needs = [ { dir = "${self.libncursesDylib}/usr/lib"; name = "ncurses"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libformDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libform-dylib";
    version = pkgs.ncurses.version;
    static = self.ncurses;
    archive = "libformw.a";
    installName = "/usr/lib/libform.5.4.dylib";
    compatVersion = "5.4.0";
    currentVersion = "5.4.0";
    links = [ "libform.dylib" ];
    needs = [ { dir = "${self.libncursesDylib}/usr/lib"; name = "ncurses"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libutilDylib = callPackage ../../pkgs/base/libutil-dylib.nix {
    src = ../../../src/Userspace/CLI/Disk/gpt/compat;
    appleSdk = pkgs.appleSdk;
  };
  liblzmaDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-liblzma-dylib";
    version = pkgs.xz.version;
    static = self.xz;
    archive = "liblzma.a";
    installName = "/usr/lib/liblzma.5.dylib";
    compatVersion = "6.0.0";
    currentVersion = "6.3.0";
    links = [ "liblzma.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libxml2Dylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libxml2-dylib";
    version = pkgs.libxml2.version;
    static = self.libxml2;
    archive = "libxml2.a";
    installName = "/usr/lib/libxml2.2.dylib";
    compatVersion = "10.0.0";
    currentVersion = "10.9.0";
    links = [ "libxml2.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libpcreDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libpcre-dylib";
    version = pkgs.pcre.version;
    static = self.pcreStatic;
    archive = "libpcre.a";
    installName = "/usr/lib/libpcre.0.dylib";
    compatVersion = "1.0.0";
    currentVersion = "1.1.0";
    links = [ "libpcre.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libcryptoDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libcrypto-dylib";
    version = "3.3.6";
    static = self.libresslStatic;
    archive = "libcrypto.a";
    installName = "/usr/lib/libcrypto.46.dylib";
    compatVersion = "47.0.0";
    currentVersion = "47.2.0";
    links = [ "libcrypto.dylib" ];
    appleSdk = pkgs.appleSdk;
  };
  libsslDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libssl-dylib";
    version = "3.3.6";
    static = self.libresslStatic;
    archive = "libssl.a";
    installName = "/usr/lib/libssl.48.dylib";
    compatVersion = "49.0.0";
    currentVersion = "49.2.0";
    links = [ "libssl.dylib" ];
    needs = [ { dir = "${self.libcryptoDylib}/usr/lib"; name = "crypto"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libeditDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libedit-dylib";
    inherit (pkgs.libedit) version;
    static = self.libeditStatic;
    archive = "libedit.a";
    installName = "/usr/lib/libedit.3.dylib";
    compatVersion = "2.0.0";
    currentVersion = "3.0.0";
    links = [ "libedit.dylib" ];
    needs = [ { dir = "${self.libncursesDylib}/usr/lib"; name = "ncurses"; } ];
    appleSdk = pkgs.appleSdk;
  };
  xarTool = callPackage ../../pkgs/base/xar-tool.nix {
    inherit (pkgs.xar) version;
    xarStatic = self.libxarStatic;
    xarDylib = self.libxarDylib;
    appleSdk = pkgs.appleSdk;
  };
  libxarDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libxar-dylib";
    inherit (pkgs.xar) version;
    static = self.libxarStatic;
    archive = "libxar.a";
    installName = "/usr/lib/libxar.1.dylib";
    currentVersion = "1.0.0";
    links = [ "libxar.dylib" ];
    # libxml2 and the digests are linked in statically, only the xar API is exported
    exported = [ "_xar_*" ];
    needs = [
      { dir = "${self.libxml2}/lib"; name = "xml2"; }
      { dir = "${self.openssl}/lib"; name = "crypto"; }
      { dir = "${self.libzDylib}/usr/lib"; name = "z"; }
      { dir = "${self.libbz2Dylib}/usr/lib"; name = "bz2"; }
    ];
    appleSdk = pkgs.appleSdk;
  };
  cabextract = callPackage ../../pkgs/base/cabextract.nix {
    cabextract = pkgs.cabextract;
    appleSdk = pkgs.appleSdk;
  };
  curl = callPackage ../../pkgs/base/curl.nix {
    curl = pkgs.curl;
    appleSdk = pkgs.appleSdk;
  };
  wget = callPackage ../../pkgs/base/wget.nix {
    wget = pkgs.wget;
    lzip = pkgs.lzip;
    appleSdk = pkgs.appleSdk;
  };
  e2fsprogs = callPackage ../../pkgs/base/e2fsprogs.nix {
    e2fsprogs = pkgs.e2fsprogs;
    appleSdk = pkgs.appleSdk;
  };
  file = callPackage ../../pkgs/base/file.nix {
    file = pkgs.file;
    appleSdk = pkgs.appleSdk;
  };
  flex = callPackage ../../pkgs/base/flex.nix {
    flex = pkgs.flex;
    appleSdk = pkgs.appleSdk;
    bison = pkgs.bison;
    gnumake = pkgs.gnumake;
    perl = pkgs.perl;
  };
  git = callPackage ../../pkgs/base/git.nix {
    git = pkgs.git;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  gnum4 = callPackage ../../pkgs/base/gnum4.nix {
    gnum4 = pkgs.gnum4;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  gnumake = callPackage ../../pkgs/base/gnumake.nix {
    gnumake = pkgs.gnumake;
    appleSdk = pkgs.appleSdk;
  };
  # PureDarwin's own SDK where the Command Line Tools keep theirs, for xcrun and clang in the guest
  cltSdk = let v = import ../../version.nix; in pkgs.runCommand "puredarwin-clt-sdk-${v.version}" {
    meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 lib.licenses.apple-psl20 ];
  } ''
    sdks=$out/Library/Developer/CommandLineTools/SDKs
    mkdir -p $sdks
    cp -RL --no-preserve=mode ${pkgs.appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk $sdks/MacOSX${v.version}.sdk
    ln -s MacOSX${v.version}.sdk $sdks/MacOSX.sdk
    # the guest's ld64 reads no .tbd stubs (it is built without libtapi), so next to each stub goes a link to
    # the library it stands for, which is in the system the SDK is installed on. usr/lib/system is where
    # libSystem's re-exports are looked up
    sdk=$sdks/MacOSX${v.version}.sdk
    for t in $(find $sdk -name '*.tbd'); do
      target=$(sed -n "s/^install-name: *'\(.*\)'.*/\1/p" $t | head -n 1)
      test -n "$target"
      case $t in
        *.framework/*) ln -s "$target" "''${t%.tbd}" ;;
        *) ln -s "$target" "''${t%.tbd}.dylib" ;;
      esac
    done
    rm -rf $sdk/usr/lib/system
    ln -s /usr/lib/system $sdk/usr/lib/system
    # libcurl, as the macOS SDK has it. CMake searches the SDK on Apple platforms, so find_package(CURL)
    # failed with libcurl on the system but not in here
    mkdir -p $sdk/usr/include/curl
    cp ${self.libcurl}/usr/include/curl/*.h $sdk/usr/include/curl/
    ln -s /usr/lib/libcurl.4.dylib $sdk/usr/lib/libcurl.dylib
    cat > $sdks/MacOSX${v.version}.sdk/SDKSettings.json <<EOF
    {"CanonicalName":"macosx${v.version}","DisplayName":"macOS ${v.version}","Version":"${v.version}","MaximumDeploymentTarget":"${v.version}.99","DefaultDeploymentTarget":"${v.version}","IsBaseSDK":"YES","ProductBuildVersion":"${v.build}"}
    EOF
  '';
  localeData = callPackage ../../pkgs/base/locale-data.nix {
    bison = pkgs.bison;
    flex = pkgs.flex;
  };
  sudo = callPackage ../../pkgs/base/sudo.nix {
    sudo = pkgs.sudo;
    appleSdk = pkgs.appleSdk;
  };
  stty = callPackage ../../pkgs/base/stty.nix {
    appleSdk = pkgs.appleSdk;
  };
  openrsync = callPackage ../../pkgs/base/openrsync.nix {
    appleSdk = pkgs.appleSdk;
  };
  mtree = callPackage ../../pkgs/base/mtree.nix {
    appleSdk = pkgs.appleSdk;
  };
  gzip = callPackage ../../pkgs/base/gzip.nix {
    appleSdk = pkgs.appleSdk;
  };
  patch = callPackage ../../pkgs/base/patch.nix {
    appleSdk = pkgs.appleSdk;
  };
  less = callPackage ../../pkgs/base/less.nix {
    less = pkgs.less;
    appleSdk = pkgs.appleSdk;
  };
  jq = callPackage ../../pkgs/base/jq.nix {
    jq = pkgs.jq;
    appleSdk = pkgs.appleSdk;
  };
  vim = callPackage ../../pkgs/base/vim.nix {
    vim = pkgs.vim;
    appleSdk = pkgs.appleSdk;
  };
  htop = callPackage ../../pkgs/base/htop.nix {
    htop = pkgs.htop;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gnumake = pkgs.gnumake;
    ncurses = self.ncurses;
  };
  nano = callPackage ../../pkgs/base/nano.nix {
    nano = pkgs.nano;
    appleSdk = pkgs.appleSdk;
  };
  openssh = callPackage ../../pkgs/base/openssh.nix {
    openssh = pkgs.openssh;
    appleSdk = pkgs.appleSdk;
  };
  openssl = callPackage ../../pkgs/base/openssl.nix {
    openssl = pkgs.openssl;
    appleSdk = pkgs.appleSdk;
    perl = pkgs.perl;
  };
  pdbless = callPackage ../../pkgs/base/pdbless.nix {
    appleSdk = pkgs.appleSdk;
  };
  pdUpdateHelper = callPackage ../../pkgs/base/pd-update-helper.nix {
    appleSdk = pkgs.appleSdk;
  };
  pdupgrade = callPackage ../../pkgs/base/pdupgrade.nix {
    appleSdk = pkgs.appleSdk;
  };
  pmset = callPackage ../../pkgs/base/pmset.nix {
    appleSdk = pkgs.appleSdk;
  };
  nproc = callPackage ../../pkgs/base/nproc.nix {
    appleSdk = pkgs.appleSdk;
  };
  plutil = callPackage ../../pkgs/base/plutil.nix {
    appleSdk = pkgs.appleSdk;
  };
  defaults = callPackage ../../pkgs/base/defaults.nix {
    appleSdk = pkgs.appleSdk;
  };
  top = callPackage ../../pkgs/base/top.nix {
    ncurses = self.ncurses;
    libutilDylib = self.libutilDylib;
    appleSdk = pkgs.appleSdk;
  };
  tree = callPackage ../../pkgs/base/tree.nix {
    tree = pkgs.tree;
    appleSdk = pkgs.appleSdk;
  };
  plisttools = callPackage ../../pkgs/base/plisttools.nix {
    appleSdk = pkgs.appleSdk;
  };
  perl = callPackage ../../pkgs/base/perl {
    perl = pkgs.perl;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  pkgconf = callPackage ../../pkgs/base/pkgconf.nix {
    pkgconf = pkgs.pkgconf-unwrapped;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    gnumake = pkgs.gnumake;
      automake = pkgs.automake;
  };
  python = callPackage ../../pkgs/base/python.nix {
    python3 = pkgs.python3;
    # _ssl and _hashlib refuse an OpenSSL built without OPENSSL_THREADS
    openssl = self.opensslThreads;
    libedit = self.libeditStatic;
    systemConfigurationInclude = ../../../src/Libraries/SystemConfiguration/include;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  shared-mime-info = callPackage ../../pkgs/base/shared-mime-info.nix {
    shared-mime-info = pkgs.shared-mime-info;
  };
  shim = callPackage ../../pkgs/boot/shim.nix { };
  shimIa32 = callPackage ../../pkgs/boot/shim-ia32.nix { };
  # the tz database CoreFoundation reads time zones from
  tzdata = pkgs.runCommand "puredarwin-tzdata" { meta.license = pkgs.tzdata.meta.license; } ''
    # CoreFoundation looks in /var/db/timezone, /usr/share/zoneinfo is the old name
    mkdir -p $out/var/db/timezone $out/usr/share $out/etc
    cp -r ${pkgs.tzdata}/share/zoneinfo $out/var/db/timezone/zoneinfo
    ln -s ../../var/db/timezone/zoneinfo $out/usr/share/zoneinfo
    ln -s /var/db/timezone/zoneinfo/UTC $out/etc/localtime
  '';
  systemFonts = callPackage ../../pkgs/base/system-fonts.nix { };
  toybox = callPackage ../../pkgs/base/toybox.nix {
    toybox = pkgs.toybox;
    appleSdk = pkgs.appleSdk;
    gnumake = pkgs.gnumake;
  };
  bc = callPackage ../../pkgs/base/bc.nix {
    bc = pkgs.gavin-bc;
    appleSdk = pkgs.appleSdk;
  };
  mandoc = callPackage ../../pkgs/base/mandoc.nix {
    mandoc = pkgs.mandoc;
    appleSdk = pkgs.appleSdk;
  };
  tcpdump = callPackage ../../pkgs/base/tcpdump.nix {
    tcpdump = pkgs.tcpdump;
    libpcap = self.libpcap;
    appleSdk = pkgs.appleSdk;
  };
  unzip = callPackage ../../pkgs/base/unzip.nix {
    unzip = pkgs.unzip;
    appleSdk = pkgs.appleSdk;
  };
  zip = callPackage ../../pkgs/base/zip.nix {
    zip = pkgs.zip;
    appleSdk = pkgs.appleSdk;
  };
  xz = callPackage ../../pkgs/base/xz.nix {
    xz = pkgs.xz;
    appleSdk = pkgs.appleSdk;
  };
  automake = callPackage ../../pkgs/base/automake.nix {
    automake = pkgs.automake;
    autoconf = pkgs.autoconf;
    perl = pkgs.perl;
  };
  cmake = callPackage ../../pkgs/base/cmake.nix {
    libcurlDylib = self.libcurl;
    inherit (pkgs) cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  # the ThinkPad X13s's device tree, which xnu-loader reads as EFI/BOOT/board.dtb, so the X13s image boots as is
  # the X13s tree xnu-loader reads from EFI/BOOT/board.dtb, with the fixups its dtb-sc8280xp-x13s makes:
  # 0x7ff00002 is the loader's /arm-io/gic (one interrupt cell, the GIC INTID), so the devices PD drives
  # take their interrupts from it
  dtbSc8280xpX13s = let
    tlmm = "/soc@0/pinctrl@f100000";
    i2c21 = "/soc@0/geniqup@8c0000/i2c@894000";
    i2c4 = "/soc@0/geniqup@9c0000/i2c@990000";        # touchscreen
    i2c11 = "/soc@0/geniqup@ac0000/i2c@a8c000";       # pm8008
    usb2 = "/soc@0/usb@a4f8800/usb@a400000";          # the multiport controller's core
    usb0 = "/soc@0/usb@a6f8800/usb@a600000";
    usb1 = "/soc@0/usb@a8f8800/usb@a800000";
    gpu = "/soc@0/gpu@3d00000";
    gmu = "/soc@0/gmu@3d6a000";
    gpusmmu = "/soc@0/iommu@3da0000";
    pcie4 = "/soc@0/pcie@1c00000";                    # the WCN6855 wifi
    venus = "/soc@0/video-codec@aa00000";             # the video decoder
    gic = { type = "x"; value = "0x7ff00002"; };
    irq = node: value: [ (gic // { inherit node; prop = "interrupt-parent"; }) { inherit node value; prop = "interrupts"; type = "u"; } ];
  in callPackage ../../pkgs/boot/linux-dtb.nix {
    # 7.3, not 6.14: its tree has PDQcomIris's video-codec@aa00000, clock-controller@abf0000 and pil_video_mem
    linuxSrc = self.linux73Src;
    dts = "qcom/sc8280xp-lenovo-thinkpad-x13s.dts";
    xz = pkgs.xz;
    fixups = [
      # PDQcomTLMM counts pins from ngpios, the tree says it with gpio-ranges
      { node = tlmm; prop = "ngpios"; type = "u"; value = "230"; }
    ]
    ++ irq tlmm "240"                 # SPI 208
    ++ irq i2c21 "619"                # SPI 587
    ++ irq i2c4 "637"                 # SPI 605
    ++ irq i2c11 "388"                # SPI 356
    ++ irq usb2 "165"                 # SPI 133
    ++ irq usb0 "835"                 # SPI 803
    ++ irq usb1 "842"                 # SPI 810
    # PDDRMmsm's a690 (src/Kernel/Extensions/Graphics/PDDRMmsm/spec/a690-sc8280xp-bringup.md section 2)
    ++ irq gpu "332"                  # SPI 300
    ++ irq gmu [ "336" "337" ]        # SPI 304 hfi, 305 gmu
    # 2 global SPIs 672-673, then the 12 context SPIs 678-689
    ++ irq gpusmmu ([ "704" "705" ] ++ map toString (pkgs.lib.range 710 721))
    # PDQcomIris (src/Kernel/Extensions/Media/PDQcomIris/spec/iris-sc8280xp-decode.md section 1)
    ++ irq venus "206"                # SPI 174
    ++ [
      # probing pcie3a (the wwan slot) reset the machine right after its root port was read
      { node = "/soc@0/pcie@1c10000"; prop = "status"; value = "disabled"; }
    ]
    # PDDesignWarePCI's iMSI for the WCN6855: msi0-3 (SPI 141-144) as GIC INTIDs, and 64MiB below 4GiB for
    # its 32-bit dma, which the loader allocates at boot (puredarwin,dma32)
    ++ irq pcie4 [ "173" "174" "175" "176" ]
    ++ [ { node = pcie4; prop = "puredarwin,dma32-size"; type = "x"; value = "0x4000000"; } ];
  };
  dtbTegra210P2371_2180 = callPackage ../../pkgs/boot/linux-dtb.nix {
    linuxSrc = self.linux614Src;
    dts = "nvidia/tegra210-p2371-2180.dts";
    fixups = [ { node = "/gpu@57000000"; prop = "status"; value = "okay"; } ];
    xz = pkgs.xz;
  };
  libcurl = callPackage ../../pkgs/base/libcurl-dylib.nix {
    inherit (pkgs) curl;
    openssl = self.opensslThreads;
    appleSdk = pkgs.appleSdk;
    autoconf = pkgs.autoconf;
    automake = pkgs.automake;
    gnum4 = pkgs.gnum4;
    gnumake = pkgs.gnumake;
  };
  libjpeg = callPackage ../../pkgs/base/libjpeg-turbo.nix {
    inherit (pkgs) libjpeg_turbo cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  libsoup = callPackage ../../pkgs/base/libsoup.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    glibNative = pkgs.glib.dev;
    inherit (pkgs) meson ninja pkg-config python3;
    libsoup = pkgs.libsoup_3;
    appleSdk = pkgs.appleSdk;
  };
  libutf8proc = callPackage ../../pkgs/base/libutf8proc.nix {
    inherit (pkgs) libutf8proc;
    appleSdk = pkgs.appleSdk;
  };
  libwebp = callPackage ../../pkgs/base/libwebp.nix {
    inherit (pkgs) libwebp cmake ninja;
    appleSdk = pkgs.appleSdk;
  };
  libxml2 = callPackage ../../pkgs/base/libxml2.nix {
    inherit (pkgs) libxml2 meson ninja python3 git;
    appleSdk = pkgs.appleSdk;
  };
  libxslt = callPackage ../../pkgs/base/libxslt.nix {
    inherit (pkgs) libxslt;
    appleSdk = pkgs.appleSdk;
  };
  # the versions libtool gives these two on Darwin
  libxsltDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libxslt-dylib";
    version = pkgs.libxslt.version;
    static = self.libxslt;
    archive = "libxslt.a";
    installName = "/usr/lib/libxslt.1.dylib";
    compatVersion = "3.0.0";
    currentVersion = "3.45.0";
    links = [ "libxslt.dylib" ];
    needs = [ { dir = "${self.libxml2Dylib}/usr/lib"; name = "xml2"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libexsltDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libexslt-dylib";
    version = pkgs.libxslt.version;
    static = self.libxslt;
    archive = "libexslt.a";
    installName = "/usr/lib/libexslt.0.dylib";
    compatVersion = "9.0.0";
    currentVersion = "9.25.0";
    links = [ "libexslt.dylib" ];
    needs = [ { dir = "${self.libxml2Dylib}/usr/lib"; name = "xml2"; } { dir = "${self.libxsltDylib}/usr/lib"; name = "xslt"; } ];
    appleSdk = pkgs.appleSdk;
  };
  libpcap = callPackage ../../pkgs/base/libpcap.nix {
    inherit (pkgs) libpcap flex bison;
    appleSdk = pkgs.appleSdk;
  };
  libpcapDylib = callPackage ../../pkgs/base/dylib-from-static.nix {
    pname = "puredarwin-libpcap-dylib";
    version = pkgs.libpcap.version;
    static = self.libpcap;
    archive = "libpcap.a";
    installName = "/usr/lib/libpcap.A.dylib";
    links = [ "libpcap.dylib" ];
    exported = [ "_pcap_*" "_bpf_*" ];
    appleSdk = pkgs.appleSdk;
  };
  libzDylib = callPackage ../../pkgs/base/libz-dylib.nix {
    inherit (pkgs) zlib;
    appleSdk = pkgs.appleSdk;
  };
  meson = callPackage ../../pkgs/base/meson.nix {
    inherit (pkgs) meson;
  };
  ninja = callPackage ../../pkgs/base/ninja.nix {
    inherit (pkgs) ninja;
    appleSdk = pkgs.appleSdk;
  };
  yajl = callPackage ../../pkgs/base/yajl.nix {
    inherit (pkgs) yajl;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
  };
  opensslThreads = self.openssl.override { withThreads = true; };
  # pd-selftest: system checks and app launches on the machine itself, compat.py's app runs on its local backend.
  # Python only, the same files on every architecture
  pd-selftest = pkgs.runCommand "puredarwin-pd-selftest" { meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ]; } ''
                d=$out/usr/share/pd-selftest
                mkdir -p $d/compat $d/appsweep $d/selftest $out/usr/bin
                cp ${../../../tools/compat/compat.py} $d/compat/compat.py
                cp ${../../../tools/compat/compatdb.py} $d/compat/compatdb.py
                cp ${../../../tools/compat/apps.json} $d/compat/apps.json
                cp ${../../../tools/appsweep/appsweep.py} $d/appsweep/appsweep.py
                cp ${../../../tools/selftest/pd-selftest.py} $d/selftest/pd-selftest.py
                printf '%s\n' '#!/bin/sh' 'exec /usr/bin/python3 /usr/share/pd-selftest/selftest/pd-selftest.py "$@"' > $out/usr/bin/pd-selftest
                chmod 755 $out/usr/bin/pd-selftest
              '';
  argon-session = pkgs.runCommand "puredarwin-argon-session" { meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ]; } ''
                install -Dm755 ${../../../src/Userspace/Argon/argon-session/argon-session} \
                  $out/usr/libexec/argon-session
                install -Dm644 ${../../../src/Userspace/Argon/argon-session/org.puredarwin.argon.plist} \
                  $out/System/Library/LaunchDaemons/org.puredarwin.argon.plist
                install -Dm755 ${../../../src/Userspace/Argon/argon-session/pd-user-session} \
                  $out/usr/libexec/pd-user-session
              '';
  cctools = self.mkPureDarwin {
              pname = "puredarwin-cctools";
              src = self.cctoolsSource;
              buildTargets = [
                "lipo_selfhost" "size_selfhost" "strings_selfhost" "checksyms_selfhost"
                "iig_selfhost" "ld64_selfhost"
                "ar_selfhost" "nm_selfhost" "libtool_selfhost" "ranlib_selfhost"
                "otool_selfhost"
                "redo_prebinding_selfhost"
                "seg_hack_selfhost" "install_name_tool_selfhost"
                "indr_selfhost" "strip_selfhost" "segedit_selfhost" "pagestuff_selfhost"
                "codesign_allocate_selfhost" "bitcode_strip_selfhost" "ctf_insert_selfhost"
                "check_dylib_selfhost" "cmpdylib_selfhost" "inout_selfhost"
                "nmedit_selfhost"
              ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableUserspace = false;
              enableTools = true;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
              extraCmakeFlags = [
                "-DPUREDARWIN_ENABLE_SELFHOST_CCTOOLS=ON"
                "-DPUREDARWIN_IIG_SOURCE=${self.iig-tools}"
                # libc++ 21 keeps basic_string, to_string and operator new in the dylib
                "-DPUREDARWIN_SELFHOST_LIBCXX_DIR=${self.libcxxDylib}/usr/lib"
                "-DPUREDARWIN_SELFHOST_LIBCXXABI_DIR=${self.libcxxabiDylib}/usr/lib"
              ];
            };
  gnutls = self.mkSharedXorgLib {
              pname = "puredarwin-gnutls";
              inherit (pkgs.gnutls) version src;
              deps = [ self.nettle-shared ];
              postPatchExtra = ''
                substituteInPlace configure lib/Makefile.in \
                  --replace ' -framework Security -framework CoreFoundation' ""
                # The keychain trust store goes with those frameworks. The header
                # is included whether or not that code path is compiled, and here
                # it is not: DEFAULT_TRUST_STORE_FILE wins the #if chain.
                substituteInPlace lib/system/certs.c \
                  --replace-fail '#ifdef __APPLE__' '#if 0'
              '';
              configureFlags = [
                "--with-default-trust-store-file=/etc/ssl/cert.pem"
                "--with-nettle-mini"
                "--with-included-libtasn1"
                "--with-included-unistring"
                "--without-p11-kit"
                "--without-idn"
                "--without-tpm"
                "--without-tpm2"
                "--without-brotli"
                "--without-zstd"
                "--without-zlib"
                "--disable-doc"
                "--disable-tools"
                "--disable-tests"
                "--disable-cxx"
                "--disable-nls"
                "--disable-libdane"
                "--disable-guile"
                "--disable-hardware-acceleration"
              ];
            };
  libSystemLink = callPackage ../../pkgs/toolchain/libsystem-link.nix { };
  frameworkLinkStubs = callPackage ../../pkgs/toolchain/framework-link-stubs.nix {
    appleSdk = pkgs.appleSdk;
  };
  # the frameworks' headers and export lists, what scope.nix gives the recipes in place of the frameworks
  frameworkStubs = import ../../pkgs/toolchain/framework-stubs ({
    inherit lib;
    inherit (pkgs) runCommand writeText python3;
    packages = self.frameworkStubsCheck.packages;
  } // lib.optionalAttrs (self ? targetTriple) { inherit (self) targetTriple; });
  # fails when a stub and the built package disagree, the flake check framework-stubs
  frameworkStubsCheck =
    let
      packages = {
        inherit (self) foundation corefoundation coregraphics coretext quartzcore corevideo applicationservices coreservices
          windowserver iokit libobjc audiotoolbox appFrameworks cocoa carbon coredata iosurface onyx2d security
          systemConfiguration diskArbitration;
        openglFramework = self.openglFrameworkNox;
        metalObjc = self.metalObjcPdNox;
      };
    in
    pkgs.callPackage ../../pkgs/toolchain/framework-stubs/check.nix ({
      inherit packages;
      inherit (self) darwinCrossToolchain;
      stubs = self.frameworkStubs;
      others = with self; [ libSystem appkit framework-compat libcxxDylib libcxxabiDylib icu kerberos opencl libxsltDylib libexsltDylib ];
    } // lib.optionalAttrs (self ? targetTriple) { inherit (self) targetTriple; }) // { inherit packages; };
  linkStubSmoke = callPackage ../../pkgs/toolchain/link-stub-smoke.nix {
    appleSdk = pkgs.appleSdk;
  };
  linkStubCheck = callPackage ../../pkgs/toolchain/link-stub-check.nix {
    appleSdk = pkgs.appleSdk;
  };
  libSystem = self.mkPureDarwin {
              pname = "puredarwin-libsystem";
              src = self.libSystemSource;
              buildTargets = [ "libSystem_B_stub" "libDER_static" "dyld" "libsystem_kernel_static" "libdispatch_static" "XPC_libnv_static" "XPC_libinfo_static" "XPC_libxpc_static" "XPC_libignition_static" "XPC_launchd_static" "XPC_launchd_mig_static" "XPC_notify_client_static" "notifyd" "logd" ];
              enableUserspace = false;
              enableKernel = false;
              installUserland = false;
              installKernel = false;
              installLibSystem = true;
            };
  nettle-shared = self.mkSharedXorgLib {
              pname = "puredarwin-nettle";
              inherit (pkgs.nettle) version src;
              configureFlags = [
                # its makefiles include every .o.d while parallel compiles still write them, a clean nix build needs none
                "--disable-dependency-tracking"
                "--enable-mini-gmp"
                "--disable-documentation"
                "--disable-assembler"
                "--disable-openssl"
              ];
            };
  # Apache NimBLE (Apache-2.0), the Bluetooth LE host pdbluetoothd runs, unchanged
  nimbleSrc = pkgs.fetchFromGitHub {
    owner = "apache";
    repo = "mynewt-nimble";
    rev = "3a0c45411138c852bfc80f20ee54947e369b89b2";
    sha256 = "1dlya5yjs256s2a7kvx45znb6zr1ykyy63c3p24w0r73nrqb7q3v";
  };
  # Mbed TLS, used under Apache-2.0 (it is Apache-2.0 OR GPL-2.0-or-later): AES-CMAC and P-256 for pairing
  mbedtlsSrc = pkgs.fetchFromGitHub {
    owner = "Mbed-TLS";
    repo = "mbedtls";
    rev = "mbedtls-3.6.8";
    sha256 = "03jmjdg94x4gm5s50wv4j86xm5sjsp6al646wy8hs413fakab8lb";
  };
  # the Bluetooth LE host for HID devices and its btutil, with the licences of what they are built from
  bluetooth = (self.mkPureDarwin {
              pname = "puredarwin-bluetooth";
              src = self.userlandSourceFor "puredarwin-bluetooth-source" [ "Daemons/pdbluetoothd" ];
              buildTargets = [ "pdbluetoothd" "btutil" ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              installUserland = false;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
              extraCmakeFlags = [
                "-DPD_NIMBLE_DIR=${self.nimbleSrc}"
                "-DPD_MBEDTLS_DIR=${self.mbedtlsSrc}"
              ];
            }).overrideAttrs (old: {
              # IOHIDResource makes HID devices only for a process holding this entitlement
              nativeBuildInputs = (old.nativeBuildInputs or [ ]) ++ [ pkgs.ldid ];
              postInstall = (old.postInstall or "") + ''
                # the bond gate's test, on the build host: a failure fails the build
                ${pkgs.stdenv.cc}/bin/cc -std=c11 -I ${../../../src/Tests/pdbluetoothd} -I ${../../../src/Userspace/Daemons/pdbluetoothd} \
                  ${../../../src/Tests/pdbluetoothd/bondgate_test.c} ${../../../src/Userspace/Daemons/pdbluetoothd/bondgate.c} -o bondgate_test
                ./bondgate_test
                d=build-nix/src/Userspace/Daemons/pdbluetoothd
                install -Dm755 "$(find $d -type f -name pdbluetoothd -perm -0100 | head -n 1)" $out/usr/sbin/pdbluetoothd
                ldid -S${../../../src/Userspace/Daemons/pdbluetoothd/pdbluetoothd.entitlements} $out/usr/sbin/pdbluetoothd
                install -Dm755 "$(find $d -type f -name btutil -perm -0100 | head -n 1)" $out/usr/bin/btutil
                install -Dm644 ${../../../src/Userspace/Daemons/pdbluetoothd/org.puredarwin.pdbluetoothd.plist} \
                  $out/System/Library/LaunchDaemons/org.puredarwin.pdbluetoothd.plist
                install -Dm644 ${self.nimbleSrc}/LICENSE $out/usr/share/doc/pdbluetoothd/LICENSE.nimble
                install -Dm644 ${self.nimbleSrc}/NOTICE $out/usr/share/doc/pdbluetoothd/NOTICE.nimble
                install -Dm644 ${self.mbedtlsSrc}/LICENSE $out/usr/share/doc/pdbluetoothd/LICENSE.mbedtls
              '';
            });
  userland = (self.mkPureDarwin {
              pname = "puredarwin-userland";
              src = self.userlandSource;
              # the command line every target ships, nix/lib/userland-targets.nix
              buildTargets = (import ../../lib/userland-targets.nix).cli ++ [ "puredarwingop_drv" "puredarwininput_drv" ];
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
              xorgDriverIncludes = [
                "${self.xorg}/usr/include/xorg"
                "${self.xorg}/usr/include"
                "${lib.getDev pkgs.xorgproto}/include"
                "${self.pixman}/include/pixman-1"
              ];
            }).overrideAttrs (old: {
              # the kernel only takes an aux KC from a process holding this entitlement
              nativeBuildInputs = (old.nativeBuildInputs or [ ]) ++ [ pkgs.ldid ];
              postInstall = (old.postInstall or "") + ''
                ldid -S${../../../src/Userspace/CLI/System/pdkext/pdkext.entitlements} "$out"/usr/sbin/pdkext
                # lspci's vendor and device names. pci.ids is BSD-3-Clause OR GPL-2.0-or-later, shipped under BSD-3
                install -Dm644 ${pkgs.hwdata}/share/hwdata/pci.ids "$out"/usr/share/misc/pci.ids
              '';
            });
  userlandNox = self.mkPureDarwin {
              pname = "puredarwin-userland-nox";
              src = self.userlandSource;
              buildTargets = (import ../../lib/userland-targets.nix).cli;
              enableProjects = false;
              enableKernel = false;
              enableLibraries = false;
              enableTools = false;
              installUserland = true;
              installKernel = false;
              prebuiltLibSystem = self.libSystem;
            };
}
