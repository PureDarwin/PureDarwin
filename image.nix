{ stdenv
  # the SDK the build compiles against, the guest's Mach userland headers come from it
, appleSdk
, lib
, baseSystem
, extraPackages ? [ ]
, kc
, xnuLoader
, legacyBoot ? null
, grubMultiboot ? null
, grubEfi ? null
, grubProtocol ? "multiboot2"
, cpio
, gptfdisk
, util-linux
, dosfstools
, mtools
, e2fsprogs
, fakeroot
, apfsprogs
, libapfsrw ? null
, iana-etc
, glib
, hfsprogs ? null
, libdmg-hfsplus ? null
, cacert
, espMB ? 64
, rootMB ? 6144
, apfsMB ? 128
, rootFsType ? "ext4"
, rootfsTarball ? false
, testAudioFile ? null
, imageFileName ? "puredarwin.img"
# the versions in SystemVersion.plist, its release is the one release file names carry (nix/version.nix)
, pdRelease ? import ./nix/version.nix
, efiBinary ? "BOOTX64.EFI"
, extraLoaders ? [ ]
, netbootOnly ? false
, useRamdisk ? false
, ramdiskMB ? 128
, ramdiskPrune ? []
# the loader, kernel and boot args inside the system tree too, so pdinstall can install from media whose ESP it cannot mount
, bootFilesInTree ? false
# fixed uuid for the ext4 root partition and filesystem, for loaders that cannot scan the disk
# and take boot-uuid from boot-args (xnu-loader turns that into an IOMedia UUID root match)
, rootUUID ? null
# the first person, { name, password ? null, realName ? name, uid ? 501 }, an administrator as on macOS with
# root locked. A password lands in the Nix store, without one loginwindow asks for it at first boot
, defaultUser ? { name = "user"; realName = "User"; }
# log the first person in at boot, on the desktop and the console, in place of root
, autoLogin ? defaultUser != null
# a device tree for xnu-loader to use in place of the firmware's, installed as EFI/BOOT/board.dtb
, boardDtb ? null
# files the loader reads from EFI/BOOT/firmware/ on the esp and passes to the kernel
, espFirmware ? []
, python3 ? null
# the commit the image is built from, named in its install manifest
, pdSourceRevision ? "unknown"
# 4096 for disks read in 4 KiB blocks, Apple's NVMe: the GPT is rewritten for them once the image is written
, gptBlockSize ? 512
# the Nix the system itself runs, for pd-update. Images built with one get the store layout by default
, systemNix ? null
# pdbless and pdupdatehelper, what pd-update puts the boot files on the ESP with
, updateTools ? [ ]
# put the system tree in /nix/store and reach the Apple paths through /run/current-system, so pd-update can switch
# generations. The default for every image that has a Nix to update with and a disk to keep generations on: not a
# ramdisk or netboot system, not a rootfs tarball, and an ext4 root (the HFS+ and APFS roots ignore letter case, and
# store paths hold files whose names differ only by it)
, nixStore ? systemNix != null && !useRamdisk && !netbootOnly && !rootfsTarball && rootFsType == "ext4"
# the release stream a store-layout system follows for pd-update, the streams are in /etc/pd-update.conf
, updateChannel ? "unstable"
# the flavour pd-update follows, the image's own when null. What an install drive puts on a disk updates to a system
# the stream has
, updateFlavour ? null
# leave room for a second generation on the root and the ESP. An install drive never updates itself and goes without
, spareGeneration ? nixStore
# public keys for root's ssh login, to drive a guest without a password
, rootAuthorizedKeys ? [ ]
# bundle ids pdkext starts at boot, a non-empty list also ships the KC's aux.kc
, auxLoad ? [ ]
, closureInfo
, runCommand
, callPackage
# headers, static libraries and the rest only a compiler in the guest reads
, developerFiles ? true
# a dyld shared cache over the staged system libraries, built on the build host by pd-cache-builder
, sharedCache ? false
, pdCacheBuilder ? null
, nix
# runs the account and store-path steps, Perl is part of Darwin too so they could run in PD itself
, perl
# the build host's makewhatis, it indexes the image's man pages into mandoc.db
, mandoc
, bootArgs ? "debug=0x218 -nogzalloc_mode keepsyms=1 serial=3 gopconsole=1 -noprogress gen9_debug=1 serial_video_mirror=1 vgpu_debug=1 pdnouveau=1"
}:

assert lib.isDerivation baseSystem;
# a null loader leaves the ESP without an EFI binary, the riscv loader is a linux Image with an initrd
assert xnuLoader == null -> !netbootOnly;
assert lib.all lib.isDerivation extraPackages;
assert legacyBoot == null || lib.isDerivation legacyBoot;
assert grubMultiboot == null || lib.isDerivation grubMultiboot;
assert grubEfi == null || lib.isDerivation grubEfi;
assert grubProtocol == "multiboot2" || grubProtocol == "linux";
# Both occupy the gap between the GPT entries and the ESP
assert legacyBoot == null || grubMultiboot == null;
assert rootFsType == "ext4" || rootFsType == "hfs" || rootFsType == "apfs";
assert sharedCache -> pdCacheBuilder != null;
assert rootFsType == "hfs" -> (hfsprogs != null && libdmg-hfsplus != null);
assert rootFsType == "apfs" -> (apfsprogs != null && libapfsrw != null);
# a ramdisk's store is only there to be installed from, pdinstall copies the live system to a disk
assert nixStore && useRamdisk -> xnuLoader != null;
assert nixStore -> updateTools != [ ];
assert spareGeneration -> nixStore;
# the login window logs in the first person, so there has to be one
assert autoLogin -> defaultUser != null;

let

  # a store-layout system also carries pd-update, which switches it to another generation, with its tools
  pdUpdate = callPackage ./nix/pkgs/base/pd-update { };
  # and its auxiliary KC in the tree, where it moves with the kernel it was linked against
  auxKc = runCommand "puredarwin-aux-kc" { } "install -Dm644 ${kc}/aux.kc $out/Library/KernelCollections/AuxiliaryKernelExtensions.kc";
  # an image with pd-rebuild-kc says which kexts its kernel collection has, system below checks what the tool makes of them
  rebuildsKc = kc ? kexts && lib.any (p: lib.getName p == "puredarwin-kc-tools-guest") extraPackages;
  kcKexts = runCommand "puredarwin-kc-kexts" { meta.license = with lib.licenses; [ mpl20 bsd2 ]; } ''
    mkdir -p $out/usr/share/kc
    printf '%s\n' ${lib.escapeShellArgs kc.kexts} > $out/usr/share/kc/kexts
  '';
  systemPackages = lib.unique (extraPackages ++ lib.optional rebuildsKc kcKexts ++ lib.optionals nixStore ([ pdUpdate ] ++ updateTools
    ++ lib.optional (systemNix != null) systemNix ++ lib.optional (auxLoad != [ ]) auxKc));
  # the kernel collection alone, the auxiliary one beside it is in the tree
  bootKernel = runCommand "puredarwin-boot-kernel" { } "install -Dm444 ${kc}/kernel $out/kernel";
  # xnu-loader's directory for each firmware, the main one first
  loaders = [ { loader = xnuLoader; inherit efiBinary; } ] ++ extraLoaders;
  # the image file name without puredarwin- and .img, as store-minimal
  flavour = lib.removePrefix "puredarwin-" (lib.removeSuffix ".img" imageFileName);

  # /usr/share/licenses and the GPL source bundle, from the packages the image carries
  licenceSet = callPackage ./nix/licences {
    packages = [ baseSystem ] ++ systemPackages;
    name = flavour;
    version = pdRelease.release;
  };

  # the build steps live in nix/image/, each as its own source so a change to one rebuilds only the
  # derivations that run it. They take store paths and options from the PD_* environment below:
  # a flag is 1 or empty, a list is space-separated (authorized keys one per line)
  flag = b: if b then "1" else "";
  words = lib.concatStringsSep " ";
  userEnv = {
    PD_USER_NAME = if defaultUser != null then defaultUser.name else "";
    PD_USER_UID = if defaultUser != null then toString (defaultUser.uid or 501) else "";
  };
  releaseEnv = {
    PD_RELEASE = pdRelease.release;
    PD_VERSION = pdRelease.version;
    PD_BUILD = pdRelease.build;
  };

  # the root filesystem as the image installs it, a store path of its own so the image can also place it in /nix/store
  systemTree = stdenv.mkDerivation ({
    pname = "puredarwin-system-tree";
    version = "0.1";
    dontUnpack = true;
    dontFixup = true;
    PD_BASE_SYSTEM = baseSystem;
    PD_EXTRA_PACKAGES = words (map toString systemPackages);
    PD_LICENCES = licenceSet.licences;
    PD_GLIB_DEV = glib.dev;
    PD_APPLE_SDK = appleSdk;
    PD_IANA_ETC = iana-etc;
    PD_CACERT = cacert;
    PD_USER_REALNAME = if defaultUser != null then defaultUser.realName or defaultUser.name else "";
    PD_AUTO_LOGIN = flag autoLogin;
    PD_ROOT_FS_TYPE = rootFsType;
    PD_TEST_AUDIO_FILE = if testAudioFile != null then "${testAudioFile}" else "";
    PD_NIX_STORE = flag nixStore;
    PD_MAKEWHATIS = "${mandoc}/bin/makewhatis";
    installPhase = ''
      runHook preInstall
      staging="$out"
      mkdir -p "$staging"
      . ${./nix/image/lib.sh}
      . ${./nix/image/layout.sh}
      . ${./nix/image/libsystem.sh}
      . ${./nix/image/caches.sh}
      . ${./nix/image/headers.sh}
      ${perl}/bin/perl ${./nix/image/accounts.pl} "$staging"
      . ${./nix/image/etc.sh}
      . ${./nix/image/launchd.sh}
      . ${./nix/image/homes.sh}
      . ${./nix/image/system.sh}
      . ${./nix/image/links.sh}
      . ${./nix/image/clt.sh}
      . ${./nix/image/perms.sh}
    '' + lib.optionalString (!developerFiles) ''
      . ${./nix/image/runtime-only.sh}
    '' + lib.optionalString nixStore ''
      # launchctl runs it before the system daemons load, it switches to the generation the loader booted
      install -m 555 ${./nix/image/rc.server} "$staging/etc/rc.server"
      ${perl}/bin/perl ${./nix/image/strip-store-paths.pl} "$staging"
    '' + ''
      . ${./nix/image/whatis.sh}
      runHook postInstall
    '';
  } // userEnv // releaseEnv // lib.optionalAttrs (defaultUser != null && (defaultUser.password or null) != null) {
    # a password lands in the Nix store either way, see defaultUser
    PD_USER_PASSWORD = defaultUser.password;
  });
  # the dyld shared cache over this tree's libraries. A generation of its own, so a switch moves the cache with
  # the dylibs it was built from
  systemCache = runCommand "puredarwin-dyld-cache-0.1" { PD_CACHE_BUILDER = pdCacheBuilder; } ''
    . ${./nix/image/shared-cache.sh}
    build_shared_cache ${systemTree} $out
  '';
  # the system closure, NixOS-shaped: sw/ is the tree, activate makes it the running generation (the image
  # build runs it too), channel and flavour pick the stream index pd-update reads, dyld/ is the shared cache
  system = runCommand "puredarwin-system-0.1" { } (''
    mkdir $out
    ln -s ${systemTree} $out/sw
  '' + lib.optionalString sharedCache ''
    ln -s ${systemCache}/System/Library/dyld $out/dyld
  '' + ''
    echo 0.1 > $out/puredarwin-version
    echo ${updateChannel} > $out/channel
    echo ${if updateFlavour != null then updateFlavour else flavour} > $out/flavour
    substitute ${./nix/image/activate.sh} $out/activate --subst-var-by system $out
    cp ${./nix/image/setuid.txt} $out/setuid
    cp ${./nix/image/modes.txt} $out/modes
    chmod 555 $out/activate
  '' + lib.optionalString (xnuLoader != null) ''
    # what install-boot puts on the ESP, copies because a loader's own store path has a 64 MiB test image beside it
    mkdir $out/loader
    echo ${efiBinary} > $out/loader/main
    ${lib.concatMapStrings (e: ''
      install -m 444 ${e.loader}/img/EFI/BOOT/${e.efiBinary} $out/loader/${e.efiBinary}
    '') loaders}
    ${lib.optionalString (legacyBoot != null) ''
      # the BIOS stages pdinstall writes in front of the ESP of a disk it erased
      mkdir $out/loader/bios
      install -m 444 ${legacyBoot}/usr/standalone/i386/{stage1,stage2,payload}.bin $out/loader/bios/
    ''}
    ln -s ${bootKernel}/kernel $out/kernel
    printf '%s' ${lib.escapeShellArg bootArgs} > $out/boot-args
    substitute ${./nix/image/install-boot.sh} $out/install-boot --subst-var-by system $out
    chmod 555 $out/install-boot
  '' + lib.optionalString (xnuLoader != null && nixStore && rebuildsKc) ''
    PD_ROOT=$out/sw PATH=${kc.kcTools}/bin:$PATH sh $out/sw/usr/sbin/pd-rebuild-kc $TMPDIR/kernel > kc.log 2>&1 || { tail -n 20 kc.log; exit 1; }
    cmp $TMPDIR/kernel $out/kernel || { echo "pd-rebuild-kc does not make this image's kernel from its files"; exit 1; }
  '');

  systemClosure = closureInfo { rootPaths = [ system ]; };

in
stdenv.mkDerivation ({
  pname = "puredarwin-image";
  version = "0.1";

  dontUnpack = true;

  nativeBuildInputs = [ gptfdisk util-linux dosfstools mtools e2fsprogs fakeroot ]
    ++ lib.optionals (grubProtocol == "linux") [ cpio ]
    ++ lib.optionals (rootFsType == "hfs") [ hfsprogs libdmg-hfsplus ]
    ++ lib.optionals (rootFsType == "apfs") [ apfsprogs libapfsrw ]
    ++ lib.optionals nixStore [ nix ];

  MTOOLS_SKIP_CHECK = "1";
  PD_SYSTEM_TREE = systemTree;
  PD_KC = kc;
  PD_XNU_LOADER = if xnuLoader != null then "${xnuLoader}" else "";
  PD_EFI_BINARY = efiBinary;
  PD_EXTRA_LOADERS = words (map (e: "${e.loader}:${e.efiBinary}") extraLoaders);
  # a store-layout image names its generation, rc.server makes that one the running system
  PD_BOOT_ARGS = bootArgs + lib.optionalString nixStore " pd_system=${system}";
  PD_ESP_MB = toString espMB;
  PD_ROOT_MB = toString rootMB;
  PD_ROOT_FS_TYPE = rootFsType;
  PD_ROOT_UUID = if rootUUID != null then rootUUID else "";
  PD_BOARD_DTB = if boardDtb != null then "${boardDtb}" else "";
  PD_ESP_FIRMWARE = words (map toString espFirmware);
  PD_LEGACY_BOOT = if legacyBoot != null then "${legacyBoot}" else "";
  PD_GRUB_MULTIBOOT = if grubMultiboot != null then "${grubMultiboot}" else "";
  PD_GRUB_EFI = if grubEfi != null then "${grubEfi}" else "";
  PD_GRUB_PROTOCOL = grubProtocol;
  PD_NETBOOT_ONLY = flag netbootOnly;
  PD_RAMDISK_MB = toString ramdiskMB;
  PD_RAMDISK_PRUNE = words ramdiskPrune;
  PD_BOOT_FILES_IN_TREE = flag bootFilesInTree;
  PD_AUX_LOAD = words auxLoad;
  PD_ROOT_AUTHORIZED_KEYS = lib.concatStringsSep "\n" rootAuthorizedKeys;
  PD_NIX_STORE = flag nixStore;
  PD_SPARE_GENERATION = flag spareGeneration;
  PD_ROOTFS_TARBALL = flag rootfsTarball;
  PD_IMAGE_FILE_NAME = imageFileName;
  PD_GPT_BLOCK_SIZE = toString gptBlockSize;
  PD_SOURCE_REVISION = pdSourceRevision;
  PD_OWNERSHIP = ./nix/image/ownership.sh;
  PD_SETUID = ./nix/image/setuid.txt;
  PD_MODES = ./nix/image/modes.txt;

  buildPhase = ''
    runHook preBuild
    printf '%s' "$PD_BOOT_ARGS" > boot-args.txt
  '' + lib.optionalString (!netbootOnly) ''
    . ${./nix/image/gpt.sh}
    . ${./nix/image/esp.sh}
  '' + lib.optionalString (!netbootOnly && (grubMultiboot != null || grubEfi != null)) ''
    . ${./nix/image/esp-grub.sh}
  '' + ''
    . ${./nix/image/stage.sh}
  '' + lib.optionalString nixStore ''
    . ${./nix/image/store.sh}
  '' + ''
    . ${./nix/image/extras.sh}
  '' + lib.optionalString (sharedCache && !nixStore) ''
    # a copied root holds a copy of the cache, a store root links to its generation's
    mkdir -p "$staging/System/Library"
    cp -r ${systemCache}/System/Library/dyld "$staging/System/Library/dyld"
    chmod -R u+w "$staging/System/Library/dyld"
  '' + lib.optionalString useRamdisk ''
    . ${./nix/image/ramdisk.sh}
  '' + lib.optionalString (!netbootOnly) (''
    . ${./nix/image/manifest.sh}
    . ${./nix/image/fs-${rootFsType}.sh}
  '' + lib.optionalString (grubMultiboot != null) ''
    . ${./nix/image/mbr-grub.sh}
  '' + lib.optionalString (legacyBoot != null) ''
    . ${./nix/image/mbr-legacy.sh}
  '') + ''
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    . ${./nix/image/install.sh}
    runHook postInstall
  '';

  passthru = { inherit systemTree system systemCache baseSystem extraPackages; inherit (licenceSet) licences sources; };

  meta = with lib; {
    description = "Bootable PureDarwin GPT disk image (xnu-loader ESP + kc-tools kernel collection + ext4 BaseSystem root + APFS test container)";
    platforms = platforms.unix;
  };
} // userEnv // releaseEnv // lib.optionalAttrs nixStore {
  PD_SYSTEM = system;
  PD_SYSTEM_CLOSURE = systemClosure;
} // lib.optionalAttrs (!netbootOnly) {
  PD_PYTHON3 = "${python3}/bin/python3";
  PD_INSTALL_MANIFEST = ./tools/pd-install-manifest.py;
} // lib.optionalAttrs (!netbootOnly && gptBlockSize == 4096) {
  PD_GPT4K = ./nix/lib/gpt4k.py;
})
