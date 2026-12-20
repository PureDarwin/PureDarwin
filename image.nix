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

  # owners and modes the store cannot keep, set under fakeroot after everything is given to root:
  # the first home is its person's, sudo is setuid. /Applications is root:admin 0755, not macOS's 0775: launchd
  # starts an app's root XPC services only when every folder above them is root-only, so installing an app
  # takes root (sudo, the installer), not just membership in admin
  ownership = lib.optionalString (defaultUser != null) ''
    chown -R ${toString (defaultUser.uid or 501)}:20 "$staging/Users/${defaultUser.name}"
  '' + ''
    if [ -d "$staging/Applications" ]; then chgrp 80 "$staging/Applications"; chmod 755 "$staging/Applications"; fi
    if [ -f "$staging/usr/bin/sudo" ]; then chmod 4755 "$staging/usr/bin/sudo"; fi
    # login is setuid root as on macOS: terminals such as Alacritty start the shell with login -flp, which
    # quietly does nothing without root
    if [ -f "$staging/usr/bin/login" ]; then chmod 4555 "$staging/usr/bin/login"; fi
    # top is setuid root as Apple ships it (INSTALL_MODE_FLAG 04555), task_for_pid on other processes needs root
    if [ -f "$staging/usr/bin/top" ]; then chmod 4555 "$staging/usr/bin/top"; fi
  '' + lib.optionalString nixStore ''
    if [ -f "$staging/usr/local/bin/sudo" ]; then chmod 4755 "$staging/usr/local/bin/sudo"; fi
  '';

in
stdenv.mkDerivation {
  pname = "puredarwin-image";
  version = "0.1";

  dontUnpack = true;

  nativeBuildInputs = [ gptfdisk util-linux dosfstools mtools e2fsprogs fakeroot ]
    ++ lib.optionals (grubProtocol == "linux") [ cpio ]
    ++ lib.optionals (rootFsType == "hfs") [ hfsprogs libdmg-hfsplus ]
    ++ lib.optionals (rootFsType == "apfs") [ apfsprogs libapfsrw ]
    ++ lib.optionals nixStore [ nix ];

  buildPhase = ''
    runHook preBuild
    export MTOOLS_SKIP_CHECK=1
    netboot_only=${if netbootOnly then "1" else "0"}
    LINUX_FS_GUID=0FC63DAF-8483-4772-8E79-3D69D8477DE4
    APFS_GUID=7C3457EF-0000-11AA-AA11-00306543ECAC
    # Apple_HFS, the type xnu-loader derives boot-uuid from (devtree.c read_hfs_uuid_from_blockio),
    # AppleFileSystemDriver then publishes boot-uuid-media for the matching volume
    HFS_GUID=48465300-0000-11AA-AA11-00306543ECAC

    if [ "$netboot_only" -eq 0 ]; then
    img=puredarwin.img
    esp_sectors=$((${toString espMB} * 2048))
    # rootMB is a floor, the partition grows to the tree that gets staged (the system tree and,
    # for a nix image, the store closure) plus a quarter and 64 MiB, and to an inode per 16 KiB
    # (mke2fs's ratio) for every path in it
    root_mb=${toString rootMB}
    root_src=(${systemTree})
${lib.optionalString nixStore ''
    mapfile -t -O 1 root_src < ${systemClosure}/store-paths
    root_src[0]=${systemTree}
''}    staged_mb=$(du -s -m -c "''${root_src[@]}" | tail -1 | cut -f1)
    staged_paths=$(find "''${root_src[@]}" | wc -l)
    need_mb=$((staged_mb + staged_mb / 4 + 64))
    inode_mb=$((staged_paths * 16 / 1024 + 64))
    [ "$need_mb" -lt "$inode_mb" ] && need_mb=$inode_mb
    if [ "$need_mb" -gt "$root_mb" ]; then
      echo "root partition: $root_mb MiB is too small for $staged_mb MiB in $staged_paths paths, using $need_mb MiB"
      root_mb=$need_mb
    fi
    root_sectors=$((root_mb * 2048))
${if rootFsType == "apfs" then ''
    img_sectors=$((2048 + esp_sectors + root_sectors + 2048))
    truncate -s $((img_sectors * 512)) $img
    sgdisk \
      -n 1:2048:+${toString espMB}M -t 1:EF00       -c 1:"EFI System Partition" \
      -n 2:0:+''${root_mb}M   -t 2:$APFS_GUID -c 2:"Darwin APFS Root" \
      $img >/dev/null

    read -r root_start root_size <<<"$(sfdisk -d $img | grep -i type=$APFS_GUID \
      | sed -E 's/.*start= *([0-9]+), *size= *([0-9]+),.*/\1 \2/')"
'' else if rootFsType == "hfs" then ''
    img_sectors=$((2048 + esp_sectors + root_sectors + 2048))
    truncate -s $((img_sectors * 512)) $img
    sgdisk \
      -n 1:2048:+${toString espMB}M -t 1:EF00       -c 1:"EFI System Partition" \
      -n 2:0:+''${root_mb}M   -t 2:$HFS_GUID  -c 2:"Darwin HFS Root" \
      $img >/dev/null

    read -r root_start root_size <<<"$(sfdisk -d $img | grep -i type=$HFS_GUID \
      | sed -E 's/.*start= *([0-9]+), *size= *([0-9]+),.*/\1 \2/')"
'' else ''
    img_sectors=$((2048 + esp_sectors + root_sectors + 2048))
    truncate -s $((img_sectors * 512)) $img
    sgdisk \
      -n 1:2048:+${toString espMB}M -t 1:EF00            -c 1:"EFI System Partition" \
      -n 2:0:+''${root_mb}M   -t 2:$LINUX_FS_GUID  -c 2:"Darwin ext4 Root"${lib.optionalString (rootUUID != null) " -u 2:${rootUUID}"} \
      $img >/dev/null

    read -r root_start root_size <<<"$(sfdisk -d $img | grep -i type=$LINUX_FS_GUID \
      | sed -E 's/.*start= *([0-9]+), *size= *([0-9]+),.*/\1 \2/')"
''}
    read -r esp_start esp_size <<<"$(sfdisk -d $img | grep -i type=C12A7328 \
      | sed -E 's/.*start= *([0-9]+), *size= *([0-9]+),.*/\1 \2/')"

    truncate -s $((esp_size * 512)) esp.img
    mkfs.vfat -F 32 -n EFI esp.img >/dev/null
    mmd -i esp.img ::/EFI ::/EFI/BOOT
${lib.optionalString (xnuLoader != null) "    mcopy -o -i esp.img ${xnuLoader}/img/EFI/BOOT/${efiBinary} ::/EFI/BOOT/${efiBinary}\n"}${lib.concatMapStrings (e: ''
    mcopy -o -i esp.img ${e.loader}/img/EFI/BOOT/${e.efiBinary} ::/EFI/BOOT/${e.efiBinary}
'') extraLoaders}
    mcopy -o -i esp.img ${kc}/kernel                          ::/EFI/BOOT/kernel
    printf '%s' ${lib.escapeShellArg bootArgs} > boot-args.txt
    mcopy -o -i esp.img boot-args.txt                          ::/EFI/BOOT/boot-args.txt
${lib.optionalString (boardDtb != null) ''
    # the device tree and its licence texts and source note
    mcopy -o -i esp.img ${boardDtb}/board.dtb                 ::/EFI/BOOT/board.dtb
    mmd -i esp.img ::/EFI/BOOT/board-dtb
    mcopy -s -o -i esp.img ${boardDtb}/SOURCE ${boardDtb}/licenses ::/EFI/BOOT/board-dtb/
''}${lib.optionalString (espFirmware != []) ''
    mmd -i esp.img ::/EFI/BOOT/firmware
${lib.concatMapStrings (f: "    mcopy -o -i esp.img ${f} ::/EFI/BOOT/firmware/${baseNameOf f}\n") espFirmware}''}${lib.optionalString (legacyBoot != null) ''
    # a stable 8.3 alias, the minimal FAT reader does not parse LFNs
    mcopy -o -i esp.img boot-args.txt                          ::/EFI/BOOT/BOOTARGS.TXT
''}
${lib.optionalString (grubMultiboot != null || grubEfi != null) (let
    grubLoader = if grubMultiboot != null then grubMultiboot else grubEfi;
  in ''
    cat > grub.cfg <<'GRUBCFG'
serial --unit=0 --speed=115200
terminal_input console serial
terminal_output console serial
set timeout=2
${if grubProtocol == "linux" then ''
menuentry "PureDarwin" {
  set gfxpayload=1024x768x32,auto
  linux /boot/xnu-loader.bzImage
  initrd /boot/initrd.cpio
  boot
}
'' else ''
menuentry "PureDarwin" {
  multiboot2 /boot/xnu-loader.elf
  module2 /EFI/BOOT/kernel /EFI/BOOT/kernel
  module2 /EFI/BOOT/boot-args.txt /EFI/BOOT/boot-args.txt
  boot
}
''}GRUBCFG
    mmd -D s -i esp.img ::/boot ::/boot/grub 2>/dev/null || true
    mcopy -o -i esp.img grub.cfg                               ::/boot/grub/grub.cfg
${if grubProtocol == "linux" then ''
    mkdir -p initrd-root/EFI/BOOT
    cp ${kc}/kernel initrd-root/EFI/BOOT/kernel
    cp boot-args.txt initrd-root/EFI/BOOT/boot-args.txt
    (cd initrd-root && find EFI | sort | cpio -o -H newc --reproducible --quiet) > initrd.cpio
    mcopy -o -i esp.img ${grubLoader}/xnu-loader.bzImage       ::/boot/xnu-loader.bzImage
    mcopy -o -i esp.img initrd.cpio                            ::/boot/initrd.cpio
'' else ''
    mcopy -o -i esp.img ${grubLoader}/xnu-loader.elf           ::/boot/xnu-loader.elf
''}${lib.optionalString (grubEfi != null) ''
    mcopy -o -i esp.img ${grubEfi}/grubx64.efi                 ::/EFI/BOOT/BOOTX64.EFI
''}
'')}
    fi

    if [ "$netboot_only" -eq 1 ]; then
      printf '%s' ${lib.escapeShellArg bootArgs} > boot-args.txt
    fi
    staging="$PWD/root-staging"
    cp -a ${systemTree} "$staging"
    # the store strips write bits and special modes: u+w gives back the staged 644 and 755, the rest is set again
    chmod -R u+w "$staging"
    chmod 444  "$staging/etc/services" "$staging/etc/protocols"
    # var/folders/pd holds the per-user folders confstr hands out: libSystem's dirhelper runs in each process, so
    # the shared parent is sticky and world-writable like /tmp and each user makes their own
    chmod 1777 "$staging/private/tmp" "$staging/private/var/tmp" "$staging/private/var/folders/pd" "$staging/private/tmp/.X11-unix" "$staging/var/run/dbus"
    chmod 700  "$staging/var/root"
${lib.optionalString bootFilesInTree ''
    mkdir -p "$staging/usr/standalone/PureDarwin"
    cp ${xnuLoader}/img/EFI/BOOT/${efiBinary} ${kc}/kernel boot-args.txt "$staging/usr/standalone/PureDarwin/"
''}${lib.optionalString (auxLoad != [ ]) ''
    # pdkext load-aux maps the aux KC from where macOS keeps it
    mkdir -p "$staging/Library/KernelCollections"
    cp ${kc}/aux.kc "$staging/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
    printf '%s\n' ${lib.escapeShellArgs auxLoad} > "$staging/etc/pdkext.load"
''}${lib.optionalString (rootAuthorizedKeys != [ ]) ''
    mkdir -p "$staging/var/root/.ssh"
    printf '%s\n' ${lib.escapeShellArgs rootAuthorizedKeys} > "$staging/var/root/.ssh/authorized_keys"
    chmod 700 "$staging/var/root/.ssh"
    chmod 600 "$staging/var/root/.ssh/authorized_keys"
''}${lib.optionalString nixStore ''
    # the closure goes into /nix/store, registered so nix-store and the collector know it
    mkdir -p "$staging/nix/store" "$staging/nix/var/nix/profiles" "$staging/run"
    while read -r p; do
      cp -a "$p" "$staging/nix/store/"
    done < ${systemClosure}/store-paths
    HOME=$TMPDIR nix-store --store "local?root=$staging" --option build-users-group "" \
      --load-db < ${systemClosure}/registration

    ln -s ${system} "$staging/nix/var/nix/profiles/system-1-link"
    ln -s system-1-link "$staging/nix/var/nix/profiles/system"
    ln -s /nix/var/nix/profiles/system "$staging/run/current-system"

    # whole directories become links, the rest of the root stays real and writable
    for d in usr/lib usr/bin usr/sbin usr/libexec usr/share bin sbin \
             System/Library/Frameworks System/Library/PrivateFrameworks System/Library/CoreServices \
             System/Library/LaunchDaemons System/Library/LaunchAgents System/Applications; do
      [ -e "${systemTree}/$d" ] || continue
      rm -rf "$staging/$d"
      ln -s "/run/current-system/sw/$d" "$staging/$d"
    done
    # the store keeps no setuid bit, so sudo gets a real copy outside it, made setuid with the ownership below
    if [ -e "${systemTree}/usr/bin/sudo" ]; then
      mkdir -p "$staging/usr/local/bin"
      cp "${systemTree}/usr/bin/sudo" "$staging/usr/local/bin/sudo"
    fi
''}

${lib.optionalString sharedCache ''
    # dyld maps it from /System/Library/dyld, the dylibs it holds stay on disk too
    ${pdCacheBuilder}/bin/pd-cache-builder -root "$staging" -output "$staging"
    ${pdCacheBuilder}/bin/dyld_shared_cache_util -info "$staging/System/Library/dyld/dyld_shared_cache_x86_64" >/dev/null
''}
${lib.optionalString useRamdisk ''
    # Build the netboot-style RAMDisk from the same minimal staging tree used
    # for the normal root image. The loader reads this file from the ESP and
    # publishes it as /chosen/memory-map/RAMDisk for XNU's md0 device.
    #
    # ext4, not FAT: a Darwin root filesystem is full of symlinks (all of
    # /usr/lib) and depends on execute bits, neither of which FAT records - the
    # mcopy loop could only skip them. Same mke2fs invocation as the root image
    # below, including the fakeroot chown, because uid 0 ownership matters just
    # as much here.
${lib.optionalString (ramdiskPrune != []) ''
    for prune in ${lib.escapeShellArgs ramdiskPrune}; do
      if [ -e "$staging/$prune" ]; then
        echo "ramdisk: pruning $prune ($(du -sh "$staging/$prune" | cut -f1))"
        rm -rf "$staging/$prune"
      fi
    done
''}
    ramdisk_img="$PWD/ramdisk.img"
    fakeroot bash <<FAKESCRIPT
    chown -R 0:0 "$staging"
    mke2fs -q -F -t ext4 \
      -b 4096 \
      -O ^orphan_file \
      -L darwin-ramdisk \
      -d "$staging" \
      `# size is a count of -b sized blocks, so MB * 1024*1024/4096` \
      "$ramdisk_img" $(( ${toString ramdiskMB} * 256 )) >/dev/null
FAKESCRIPT
    cat > ramdisk-debugfs.cmds <<'EOF'
set_inode_field /private/var/empty mode 040755
EOF
${lib.optionalString (auxLoad != [ ]) ''
    # with SIP on the kernel maps only an aux KC carrying SF_RESTRICTED, ext4 keeps it in trusted.bsdflags
    printf '\000\000\010\000' > restricted.bin
    echo "ea_set -f restricted.bin /Library/KernelCollections/AuxiliaryKernelExtensions.kc trusted.bsdflags" >> ramdisk-debugfs.cmds
''}    debugfs -w -f ramdisk-debugfs.cmds "$ramdisk_img" >/dev/null

    if [ "$netboot_only" -eq 0 ]; then
      mcopy -o -i esp.img "$ramdisk_img" ::/ramdisk.img
    fi
''}

    # Embed the completed ESP only after the optional ramdisk has been added.
    if [ "$netboot_only" -eq 0 ]; then
      dd if=esp.img of=$img bs=512 seek=$esp_start count=$esp_size conv=notrunc status=none
    fi

    if [ "$netboot_only" -eq 0 ]; then
    echo "Image X11 executables:"
    for executable in Xvfb Xorg xeyes xterm i3 i3bar i3-msg startx dmenu; do
      found=
      for candidate in \
        "$staging/bin/$executable" \
        "$staging/usr/bin/$executable"
      do
        if [ -x "$candidate" ]; then
          echo "  $candidate"
          found=1
          break
        fi
      done

      if [ -z "$found" ]; then
        echo "warning: $executable was not installed into the image" >&2
      fi
    done

    # the install manifest: every path the root ships with owner, mode and sha256, and the ESP's files, for an
    # updater to tell the system from a person's data. Made last, under the same fakeroot ownership as the
    # filesystem below, and it is in the tree before the filesystem is made from it
    fakeroot bash <<FAKESCRIPT
    chown -R 0:0 "$staging"
${ownership}    if [ -d "$staging/private/var/empty" ]; then chmod 755 "$staging/private/var/empty"; fi
    ${python3}/bin/python3 ${./tools/pd-install-manifest.py} --root "$staging" --esp esp.img \
      --release ${pdRelease.release} --version ${pdRelease.version} --build ${pdRelease.build} \
      --commit ${pdSourceRevision}
FAKESCRIPT

    truncate -s $((root_size * 512)) root.img

${lib.optionalString (rootFsType == "hfs") ''
    # HFS+ here is case-INSENSITIVE (hfsplus/libdmg only speak the
    # case-insensitive catalog order), so fail loudly on any staged paths
    # that would collide.
    # A symlink whose name differs from its target only in case (Thunar ->
    # thunar) is a compatibility alias for a name this filesystem already
    # resolves, so it is redundant here rather than a conflict. Drop those
    # before looking for collisions that actually cost content.
    while IFS= read -r link; do
      target=$(readlink "$staging/$link")
      case "$target" in
        */*) continue ;;  # not a sibling alias; leave it for the check below
      esac
      if [ "$(basename "$link" | tr 'A-Z' 'a-z')" = "$(echo "$target" | tr 'A-Z' 'a-z')" ] &&
         [ "$(basename "$link")" != "$target" ]; then
        echo "dropping case-alias symlink ./$link -> $target (HFS+ resolves it already)"
        rm -f "$staging/$link"
      fi
    done < <(cd "$staging" && find . -type l -printf '%P\n')

    collisions=$( (cd "$staging" && find . | tr 'A-Z' 'a-z' | sort | uniq -d) || true)
    if [ -n "$collisions" ]; then
      echo "error: case-colliding paths in staging tree (HFS+ is case-insensitive):" >&2
      echo "$collisions" >&2
      exit 1
    fi

    mkfs.hfsplus -v PureDarwin root.img >/dev/null

    printf 'PDHFSRT1' | dd of=root.img bs=1 seek=$((1024 + 104)) conv=notrunc status=none
    printf 'PDHFSRT1' | dd of=root.img bs=1 seek=$((root_size * 512 - 1024 + 104)) conv=notrunc status=none

    tar --format=ustar --owner=0 --group=0 --hard-dereference \
      -cf staging.tar -C "$staging" .
    if ! hfsplus root.img untar staging.tar > untar.log 2>&1; then
      echo "hfsplus untar failed; last lines:" >&2
      tail -40 untar.log >&2
      exit 1
    fi

    for path in /bin /usr/bin /usr/lib /etc; do
      hfsplus root.img ls "$path" >/dev/null
    done
    hfsplus root.img ls /usr/lib | grep -q libSystem.B.dylib
    hfsplus root.img ls /bin | grep -q zsh

    dd if=root.img of=$img bs=512 seek=$root_start count=$root_size conv=notrunc,sparse status=none
''}
${lib.optionalString (rootFsType == "apfs") ''
    # mkapfs makes an empty container; libapfsrw fills it. No root or mount
    # needed, so this works in the sandbox; fakeroot preserves uid/gid.
    truncate -s $((root_size * 512)) root.img
    mkapfs -L PDROOT root.img
    fakeroot bash <<FAKESCRIPT
    chown -R 0:0 "$staging"
${ownership}    apfsrw populate root.img "$staging"
FAKESCRIPT
    # the boot volume has to be the System role, mkapfs leaves it None and nothing matches boot-uuid
    apfsrw role root.img system
    apfsrw ls root.img >/dev/null
    dd if=root.img of=$img bs=512 seek=$root_start count=$root_size conv=notrunc,sparse status=none
''}
${lib.optionalString (rootFsType == "ext4") ''
    # mke2fs -d records each source file's uid/gid, and under Nix the whole
    # staging tree is owned by the unprivileged build user (uid 1000/gid 100),
    # not root. That breaks anything that checks for root ownership. This fixes that issue.
    fakeroot bash <<FAKESCRIPT
    chown -R 0:0 "$staging"
${ownership}    mke2fs -q -F -t ext4 \
      -b 4096 \
      -O ^orphan_file \
      -L darwin-ext4 ${lib.optionalString (rootUUID != null) "-U ${rootUUID} "}\
      -d "$staging" \
      root.img >/dev/null
${lib.optionalString rootfsTarball ''
    tar --numeric-owner --sort=name --mtime=@1 -C "$staging" -czf rootfs.tar.gz .
''}
FAKESCRIPT
    # /private/var/empty must be 0755 (mke2fs -d may have staged it u+rwX-only).
    cat > root-debugfs.cmds <<'EOF'
set_inode_field /private/var/empty mode 040755
EOF
${lib.optionalString (auxLoad != [ ]) ''
    printf '\000\000\010\000' > restricted.bin
    echo "ea_set -f restricted.bin /Library/KernelCollections/AuxiliaryKernelExtensions.kc trusted.bsdflags" >> root-debugfs.cmds
''}    debugfs -w -f root-debugfs.cmds root.img >/dev/null

    dd if=root.img of=$img bs=512 seek=$root_start count=$root_size conv=notrunc,sparse status=none
''}
${lib.optionalString (grubMultiboot != null) ''
    le() { # value bytes -> little-endian binary on stdout
      local v=$1 n=$2 i
      for ((i = 0; i < n; i++)); do printf "\\x$(printf %02x $(( (v >> (8 * i)) & 0xff )))"; done
    }
    core_lba=34
    core_sectors=$((($(stat -c %s ${grubMultiboot}/core.img) + 511) / 512))
    test $((core_lba + core_sectors)) -le 2048
    cp ${grubMultiboot}/boot.img grub-boot.img
    cp ${grubMultiboot}/core.img grub-core.img
    chmod u+w grub-boot.img grub-core.img
    # What grub-bios-setup would write: boot.img's kernel sector, and
    # diskboot's blocklist for the rest of core.img
    le $core_lba 8 | dd of=grub-boot.img bs=1 seek=$((0x5c)) conv=notrunc status=none
    le $((core_lba + 1)) 8 | dd of=grub-core.img bs=1 seek=$((0x1f4)) conv=notrunc status=none
    le $((core_sectors - 1)) 2 | dd of=grub-core.img bs=1 seek=$((0x1fc)) conv=notrunc status=none
    # Keep the protective MBR's partition table and signature (bytes 440-511)
    dd if=grub-boot.img of=$img bs=1 count=440 conv=notrunc status=none
    dd if=grub-core.img of=$img bs=512 seek=$core_lba conv=notrunc status=none
''}
${lib.optionalString (legacyBoot != null) ''
    stage2_sectors=$((($(stat -c %s ${legacyBoot}/usr/standalone/i386/stage2.bin) + 511) / 512))
    payload_sectors=$((($(stat -c %s ${legacyBoot}/usr/standalone/i386/payload.bin) + 511) / 512))
    test $((34 + stage2_sectors + payload_sectors)) -le 2048

    # Preserve sgdisk's protective partition entry and signature at bytes
    # 446-511. The remaining loader stages fit between the GPT array and ESP.
    dd if=${legacyBoot}/usr/standalone/i386/stage1.bin of=$img \
      bs=1 count=446 conv=notrunc status=none
    dd if=${legacyBoot}/usr/standalone/i386/stage2.bin of=$img \
      bs=512 seek=34 conv=notrunc status=none
    dd if=${legacyBoot}/usr/standalone/i386/payload.bin of=$img \
      bs=512 seek=$((34 + stage2_sectors)) conv=notrunc status=none
''}
    fi
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out
${lib.optionalString netbootOnly ''
    cp ${xnuLoader}/img/EFI/BOOT/${efiBinary} $out/${efiBinary}
    cp ${kc}/kernel $out/kernel
    cp boot-args.txt $out/boot-args.txt
    cp ramdisk.img $out/ramdisk.img
${lib.optionalString (boardDtb != null) ''
    cp ${boardDtb}/board.dtb $out/board.dtb
    mkdir -p $out/board-dtb
    cp -r ${boardDtb}/SOURCE ${boardDtb}/licenses $out/board-dtb/
''}''}
${lib.optionalString (!netbootOnly) ''
${lib.optionalString (gptBlockSize == 4096) ''
    ${python3}/bin/python3 ${./nix/lib/gpt4k.py} puredarwin.img
''}
    cp --sparse=always puredarwin.img $out/${imageFileName}
''}
${lib.optionalString rootfsTarball ''
    cp rootfs.tar.gz $out/rootfs.tar.gz
''}
    runHook postInstall
  '';

  passthru = { inherit systemTree system baseSystem extraPackages; inherit (licenceSet) licences sources; };

  meta = with lib; {
    description = "Bootable PureDarwin GPT disk image (xnu-loader ESP + kc-tools kernel collection + ext4 BaseSystem root + APFS test container)";
    platforms = platforms.unix;
  };
}
