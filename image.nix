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
# the file for a ChromeOS kernel partition after the root, for firmware that starts its kernel from one
, chromeosKernel ? null
# 4096 for disks read in 4 KiB blocks, Apple's NVMe: the GPT is rewritten for them once the image is written
, gptBlockSize ? 512
# put the system tree in /nix/store and reach the Apple paths through /run/current-system
, nixStore ? false
# public keys for root's ssh login, to drive a guest without a password
, rootAuthorizedKeys ? [ ]
# bundle ids pdkext starts at boot, a non-empty list also ships the KC's aux.kc
, auxLoad ? [ ]
, closureInfo
, runCommand
, callPackage
# a dyld shared cache over the staged system libraries, built on the build host by pd-cache-builder
, sharedCache ? false
, pdCacheBuilder ? null
, nix
# runs the account and store-path steps, Perl is part of Darwin too so they could run in PD itself
, perl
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
assert sharedCache -> (pdCacheBuilder != null && !nixStore);
assert rootFsType == "hfs" -> (hfsprogs != null && libdmg-hfsplus != null);
assert rootFsType == "apfs" -> (apfsprogs != null && libapfsrw != null);
assert nixStore -> !useRamdisk;
# the login window logs in the first person, so there has to be one
assert autoLogin -> defaultUser != null;

let

  # /usr/share/licenses and the GPL source bundle, from the packages the image carries
  licenceSet = callPackage ./nix/licences {
    packages = [ baseSystem ] ++ extraPackages;
    name = lib.removePrefix "puredarwin-" (lib.removeSuffix ".img" imageFileName);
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
    PD_EXTRA_PACKAGES = words (map toString extraPackages);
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
    '' + lib.optionalString nixStore ''
      ${perl}/bin/perl ${./nix/image/strip-store-paths.pl} "$staging"
    '' + ''
      runHook postInstall
    '';
  } // userEnv // releaseEnv // lib.optionalAttrs (defaultUser != null && (defaultUser.password or null) != null) {
    # a password lands in the Nix store either way, see defaultUser
    PD_USER_PASSWORD = defaultUser.password;
  });
  # the system closure, NixOS-shaped: sw/ is the tree, the version file sits beside it
  system = runCommand "puredarwin-system-0.1" { } ''
    mkdir $out
    ln -s ${systemTree} $out/sw
    echo 0.1 > $out/puredarwin-version
  '';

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
  PD_BOOT_ARGS = bootArgs;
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
  PD_ROOTFS_TARBALL = flag rootfsTarball;
  PD_IMAGE_FILE_NAME = imageFileName;
  PD_GPT_BLOCK_SIZE = toString gptBlockSize;
  PD_SOURCE_REVISION = pdSourceRevision;
  PD_OWNERSHIP = ./nix/image/ownership.sh;

  buildPhase = ''
    runHook preBuild
    printf '%s' "$PD_BOOT_ARGS" > boot-args.txt
  '' + lib.optionalString (!netbootOnly) ''
    . ${./nix/image/gpt.sh}
  '' + lib.optionalString (!netbootOnly && chromeosKernel != null) ''
    . ${./nix/image/gpt-chromeos.sh}
  '' + lib.optionalString (!netbootOnly) ''
    . ${./nix/image/esp.sh}
  '' + lib.optionalString (!netbootOnly && (grubMultiboot != null || grubEfi != null)) ''
    . ${./nix/image/esp-grub.sh}
  '' + ''
    . ${./nix/image/stage.sh}
  '' + lib.optionalString nixStore ''
    . ${./nix/image/store.sh}
  '' + lib.optionalString sharedCache ''
    . ${./nix/image/shared-cache.sh}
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

  passthru = { inherit systemTree system baseSystem extraPackages; inherit (licenceSet) licences sources; };

  meta = with lib; {
    description = "Bootable PureDarwin GPT disk image (xnu-loader ESP + kc-tools kernel collection + ext4 BaseSystem root + APFS test container)";
    platforms = platforms.unix;
  };
} // userEnv // releaseEnv // lib.optionalAttrs nixStore {
  PD_SYSTEM = system;
  PD_SYSTEM_CLOSURE = systemClosure;
} // lib.optionalAttrs (chromeosKernel != null) {
  PD_CHROMEOS_KERNEL = chromeosKernel;
} // lib.optionalAttrs sharedCache {
  PD_CACHE_BUILDER = pdCacheBuilder;
} // lib.optionalAttrs (!netbootOnly) {
  PD_PYTHON3 = "${python3}/bin/python3";
  PD_INSTALL_MANIFEST = ./tools/pd-install-manifest.py;
} // lib.optionalAttrs (!netbootOnly && gptBlockSize == 4096) {
  PD_GPT4K = ./nix/lib/gpt4k.py;
})
