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

let

  # /usr/share/licenses and the GPL source bundle, from the packages the image carries
  licenceSet = callPackage ./nix/licences {
    packages = [ baseSystem ] ++ extraPackages;
    name = lib.removePrefix "puredarwin-" (lib.removeSuffix ".img" imageFileName);
    version = pdRelease.release;
  };

  # the system and service accounts an image can have (Nix's build users and the first person are made
  # further down). The uid is fixed here so it means one thing in every image. A row with `when` is
  # written only if that file is in the staged tree, so a service's account ships with the service: the
  # file has to come from a package, the plists installPhase writes itself are staged after the accounts.
  # ownGroup = false is for the accounts whose gid /etc/group already has a line for (wheel, daemon, nobody)
  accounts = [
    { name = "root"; uid = 0; gecos = "System Administrator"; home = "/var/root"; shell = "/bin/sh"; ownGroup = false; }
    { name = "daemon"; uid = 1; gecos = "System Services"; home = "/var/root"; ownGroup = false; }
    { name = "sshd"; uid = 74; gecos = "Privilege-separated SSH"; }
    { name = "messagebus"; uid = 96; gecos = "D-Bus Message Daemon User"; }
    { name = "_trustd"; uid = 282; gecos = "trustd"; }
    { name = "_securityagent"; uid = 92; gecos = "SecurityAgent"; }
    { name = "_fingerprintd"; uid = 260; gecos = "Fingerprint Service";
      when = "System/Library/LaunchDaemons/org.puredarwin.fingerprintd.plist"; }
    # the x13s's video decoder daemon, which ships in the sc8280xp bundle only (nix/arm64.nix)
    { name = "_pdirisdec"; uid = 284; gecos = "Video Decoder";
      when = "System/Library/LaunchDaemons/org.puredarwin.pdirisdec.plist"; }
    { name = "nobody"; uid = -2; gecos = "Unprivileged User"; ownGroup = false; }
  ];

  # the shell that adds one account to /etc/passwd, /etc/master.passwd and /etc/group
  writeAccount = a: let
    id = toString a.uid;
    home = a.home or "/var/empty";
    shell = a.shell or "/usr/bin/false";
    lines = ''
      echo '${a.name}:*:${id}:${id}:${a.gecos}:${home}:${shell}' >> $staging/etc/passwd
      echo '${a.name}:*:${id}:${id}::0:0:${a.gecos}:${home}:${shell}' >> $staging/etc/master.passwd
    '' + lib.optionalString (a.ownGroup or true) ''
      echo '${a.name}:*:${id}:' >> $staging/etc/group
    '';
  in if a ? when then ''
    if [ -e "$staging/${a.when}" ]; then
    ${lines}fi
  '' else lines;

  # the root filesystem as the image installs it, a store path of its own so the image can also place it in /nix/store
  systemTree = stdenv.mkDerivation {
    pname = "puredarwin-system-tree";
    version = "0.1";
    dontUnpack = true;
    dontFixup = true;
    installPhase = ''
    runHook preInstall
    staging="$out"
    mkdir -p "$staging"

    copyPackage() {
      local package="$1"

      echo "Installing $package into image staging tree"

      if [ ! -d "$package" ]; then
        echo "error: package path does not exist or is not a directory: $package" >&2
        exit 1
      fi

      # A package may ship a top-level symlink (libiconv's include -> usr/include)
      # purely so build-time consumers can say -I$dep/include. cp -a cannot put
      # that over the staging tree's real directory, and it is not runtime
      # content anyway, so skip those rather than fail the image.
      local entry base
      for entry in "$package"/* "$package"/.[!.]*; do
        [ -e "$entry" ] || continue
        base="$(basename "$entry")"
        if [ -L "$entry" ] && [ -d "$staging/$base" ] && [ ! -L "$staging/$base" ]; then
          echo "  skipping $base (symlink would clobber staged directory)"
          continue
        fi
        if [ -d "$entry" ] && [ -L "$staging/$base" ]; then
          echo "  replacing $base symlink with staged directory"
          rm "$staging/$base"
        fi
        # replace files and never write through a staged symlink (framework-compat's CoreFoundation
        # binary lands on corefoundation's link to /usr/lib/libCoreFoundation.dylib)
        cp -a --remove-destination -- "$entry" "$staging"/
      done
      chmod -R u+rwX "$staging"
    }

    copyPackage "${baseSystem}";

    ${lib.concatMapStringsSep "\n" (package: ''
      copyPackage "${package}";
    '') extraPackages}
    copyPackage "${licenceSet.licences}"
    for dir in \
      System/Library/StartupItems \
      usr \
      usr/bin \
      usr/lib \
      usr/lib/system \
      usr/sbin \
      usr/share \
      usr/share/X11 \
      bin \
      sbin \
      boot \
      dev \
      etc \
      etc/fonts \
      private/tmp \
      private/var/tmp \
      private/var/folders/pd \
      private/tmp/.X11-unix \
      var \
      var/cache \
      var/cache/fontconfig \
      var/root \
      var/root/.cache \
      var/run \
      var/run/dbus \
      var/db \
      var/db/dhcpclient \
      var/db/dhcpclient/leases \
      var/log \
      var/empty
    do
      mkdir -p "$staging/$dir"
    done

    # macOS layout: the real temporary directories live under /private, with
    # /tmp and /var/tmp as symlinks. Nix's sandbox allows /private/tmp, and the
    # kernel resolves paths through the symlink before checking them.
    for tmpdir in tmp:private/tmp var/tmp:../private/var/tmp; do
      link="$staging/''${tmpdir%%:*}"
      target="''${tmpdir#*:}"
      if [ -d "$link" ] && [ ! -L "$link" ]; then
        cp -a "$link"/. "$(dirname "$link")/$target"/
        rm -rf "$link"
      fi
      ln -sfn "$target" "$link"
    done
    # /var is private/var as on macOS, so a path through either one finds the same files
    rm "$staging/var/tmp"
    cp -a "$staging/var"/. "$staging/private/var"/
    rm -rf "$staging/var"
    ln -s private/var "$staging/var"

    for dylib in "$staging"/lib/*.dylib; do
      [ -e "$dylib" ] || continue
      base=$(basename "$dylib")
      [ -e "$staging/usr/lib/$base" ] || ln -s "../../lib/$base" "$staging/usr/lib/$base"
    done

    # Match the SDK libraries that re-export libSystem.B.dylib. Some
    # third-party binaries bind to these names directly.
    for alias in libc libdl libm libpthread; do
      link="$staging/usr/lib/$alias.dylib"
      if [ ! -e "$link" ] && [ ! -L "$link" ]; then
        ln -s libSystem.B.dylib "$link"
      fi
    done

    # mke2fs -d (below, ext4 variant) silently drops genuinely-empty
    # directories when populating the image
    touch "$staging/var/run/dbus/.keep"

    schemaDir="$staging/share/glib-2.0/schemas"
    mkdir -p "$schemaDir"
    find "$staging/share/gsettings-schemas" -name '*.gschema.xml' -exec cp -t "$schemaDir" {} + 2>/dev/null || true
    if [ -n "$(ls -A "$schemaDir" 2>/dev/null)" ]; then
      ${glib.dev}/bin/glib-compile-schemas "$schemaDir"
      echo "Compiled $(ls "$schemaDir"/*.gschema.xml 2>/dev/null | wc -l) GSettings schemas"
    else
      echo "warning: no GSettings schemas found to compile" >&2
    fi

    loaderDir="$staging/lib/gdk-pixbuf-2.0/2.10.0/loaders"
    if [ -e "$loaderDir/libpixbufloader-svg.so" ]; then
      cat > "$staging/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache" <<'LOADERS'
# GdkPixbuf Image Loader Modules file
# Automatically generated file, do not edit
#
"/lib/gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader-svg.so"
"svg" 6 "gdk-pixbuf" "Scalable Vector Graphics" "LGPL"
"image/svg+xml" "image/svg" "image/svg-xml" "image/vnd.adobe.svg+xml" "text/xml-svg" "image/svg+xml-compressed" ""
"svg" "svgz" "svg.gz" ""
" <svg" "*    " 100
" <!DOCTYPE svg" "*             " 100

LOADERS
      echo "Wrote gdk-pixbuf loaders.cache with the librsvg SVG loader"
    else
      echo "warning: SVG pixbuf loader not staged; symbolic icons will not render" >&2
    fi

    for compat in libSystem libc libm libpthread libdl libinfo; do
      ln -sf libSystem.B.dylib "$staging/usr/lib/$compat.dylib"
    done
    # libresolv and libbsm are built into libSystem, clients linked against the separate
    # macOS dylibs find their symbols through these names
    for compat in libresolv.9 libresolv libbsm.0 libbsm; do
      ln -sf libSystem.B.dylib "$staging/usr/lib/$compat.dylib"
    done

    # System C headers for in-guest compilers (tcc): staged by the libsystem
    # build under pd-guest-headers/ (see build.nix) so cross-built ports never
    # see them; the guest gets them at /usr/include.
    if [ -d "$staging/pd-guest-headers" ]; then
      mkdir -p "$staging/usr/include"
      # Copy via an independent intermediate so this can't hit a "same file"
      # error when a staged package left usr/include hardlinked to the
      # pd-guest-headers inode (happens for the userland+stripped base combo);
      # the intermediate has fresh inodes, so the final copy always overwrites
      # cleanly. Result is identical to a plain cp for every image.
      rm -rf "$staging/.pd-guest-headers-tmp"
      cp -a "$staging/pd-guest-headers" "$staging/.pd-guest-headers-tmp"
      cp -a "$staging/.pd-guest-headers-tmp"/. "$staging/usr/include/"
      rm -rf "$staging/.pd-guest-headers-tmp" "$staging/pd-guest-headers"
      # the Mach userland headers as the build's SDK has them, the MIG interfaces (task.h, clock.h, ...) and
      # libsystem_kernel's own (vm_page_size.h, mach_init.h), over the raw xnu ones
      cp -RL ${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/include/mach/. "$staging/usr/include/mach/"
      chmod -R u+w "$staging/usr/include/mach"
      sdkInclude=${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
      # the rest of what the SDK has that frameworks compile against, so a guest clang needs no sysroot
      for h in libproc.h ptrcheck.h; do
        cp -L "$sdkInclude/usr/include/$h" "$staging/usr/include/"
      done
      if [ -d "$staging/System/Library/Frameworks/IOKit.framework/Versions/A/Headers/graphics" ]; then
        cp -L "$sdkInclude/System/Library/Frameworks/IOKit.framework/Headers/graphics/IOGraphicsTypes.h" \
          "$staging/System/Library/Frameworks/IOKit.framework/Versions/A/Headers/graphics/"
      fi
    fi
    # libxpc's public headers, the build's copy stays in /pd-xpc-dev for the private ones
    if [ -d "$staging/pd-xpc-dev/include/xpc" ]; then
      mkdir -p "$staging/usr/include/servers"
      cp -RL "$staging/pd-xpc-dev/include/xpc" "$staging/usr/include/"
      cp -L "$staging/pd-xpc-dev/include/servers/bootstrap.h" "$staging/usr/include/servers/"
      for h in bootstrap.h launch.h vproc.h; do
        cp -L "$staging/pd-xpc-dev/include/$h" "$staging/usr/include/"
      done
      chmod -R u+w "$staging/usr/include"
    fi

    # the uids are the same in every image, so a uid means one thing everywhere. Which accounts an image
    # has depends on what it ships (accounts above). Darwin's libinfo file_module reads /etc/master.passwd
    # when euid==0 (the root-only file that carries the hashes) and does NOT fall back to /etc/passwd, so
    # without it every getpwnam/getpwuid fails for root - which breaks dbus, login and anything else
    # resolving a user. Its format is the BSD one: class, change and expire sit between gid and gecos.
    : > $staging/etc/passwd
    : > $staging/etc/master.passwd
    cat > $staging/etc/group <<'EOF'
wheel:*:0:root
daemon:*:1:root
EOF
${lib.concatMapStrings writeAccount accounts}
    cat >> $staging/etc/group <<'EOF'
nogroup:*:-1:
nobody:*:-2:
staff:*:20:root
EOF
    chmod 600 $staging/etc/master.passwd
${lib.optionalString (defaultUser != null) ''
    # the first person, kept the macOS way in dslocal with a SALTED-SHA512-PBKDF2 hash
    ${python3}/bin/python3 - "$staging" ${lib.escapeShellArg defaultUser.name} ${lib.escapeShellArg (defaultUser.realName or defaultUser.name)} \
      ${toString (defaultUser.uid or 501)} ${lib.optionalString ((defaultUser.password or null) != null) (lib.escapeShellArg defaultUser.password)} <<'PYEOF'
import hashlib, os, plistlib, sys, uuid
root, name, real, uid = sys.argv[1:5]
password = sys.argv[5] if len(sys.argv) > 5 else None
node = os.path.join(root, "var/db/dslocal/nodes/Default")
for d, mode in (("users", 0o700), ("groups", 0o755)):
    os.makedirs(os.path.join(node, d), exist_ok=True)
    os.chmod(os.path.join(node, d), mode)
home = "/Users/" + name
record = {"name": [name], "uid": [uid], "gid": ["20"], "realname": [real], "home": [home], "shell": ["/bin/zsh"],
          "generateduid": [str(uuid.uuid4()).upper()]}
if password is not None:
    salt = os.urandom(32)
    entropy = hashlib.pbkdf2_hmac("sha512", password.encode(), salt, 40000, 128)
    record["ShadowHashData"] = [plistlib.dumps({"SALTED-SHA512-PBKDF2": {"entropy": entropy, "salt": salt, "iterations": 40000}},
                                               fmt=plistlib.FMT_BINARY)]
path = os.path.join(node, "users", name + ".plist")
with open(path, "wb") as f:
    plistlib.dump(record, f, fmt=plistlib.FMT_XML)
os.chmod(path, 0o600)
with open(os.path.join(node, "users.passwd"), "w") as f:
    f.write("%s:*:%s:20:%s:%s:/bin/zsh\n" % (name, uid, real.replace(":", " "), home))
for d in ("", "/Desktop", "/Documents", "/Downloads", "/Library", "/Library/Preferences", "/Pictures"):
    os.makedirs(root + home + d, exist_ok=True)
admin = os.path.join(node, "groups", "admin.plist")
with open(admin, "wb") as f:
    plistlib.dump({"name": ["admin"], "gid": ["80"], "passwd": ["*"], "users": ["root", name]}, f, fmt=plistlib.FMT_XML)
os.chmod(admin, 0o644)
PYEOF
''}

    # Nix's build users: macOS numbering (nixbld gid 350, _nixbldN uid 350+N).
    # Nix finds them through the group's member list, so every user is named there.
    if [ -e "$staging/usr/bin/nix-daemon" ]; then
      members=""
      for n in $(seq 1 32); do
        uid=$((350 + n))
        echo "_nixbld$n:*:$uid:350:Nix build user $n:/var/empty:/usr/bin/false" >> $staging/etc/passwd
        echo "_nixbld$n:*:$uid:350::0:0:Nix build user $n:/var/empty:/usr/bin/false" >> $staging/etc/master.passwd
        members="$members''${members:+,}_nixbld$n"
      done
      echo "nixbld:*:350:$members" >> $staging/etc/group
    fi
    cp ${iana-etc}/etc/services $staging/etc/services
    cp ${iana-etc}/etc/protocols $staging/etc/protocols
    cat > $staging/etc/hosts <<'EOF'
127.0.0.1	localhost puredarwin
::1		localhost puredarwin
EOF
    cat > $staging/etc/fstab <<'EOF'
#
# Static filesystem mount table. The root filesystem is mounted by the kernel
# using the boot-uuid/boot-args, so it deliberately has no entry here.
#
EOF
    cat > $staging/etc/profile <<'EOF'
export PATH="/bin:/sbin:/usr/bin:/usr/sbin''${PD_SHELL_PATH:+:$PD_SHELL_PATH}"
export TERM=''${TERM:-vt220}
export SHELL=''${SHELL:-/bin/zsh}
# login sets these, a shell started without them takes them from the user it runs as
_pd_uid=$(id -u 2>/dev/null)
[ -n "$USER" ] || USER=$(id -un 2>/dev/null)
export USER=''${USER:-root}
export LOGNAME=''${LOGNAME:-$USER}
[ -n "$HOME" ] || eval "HOME=~$USER"
case $HOME in ""|"~"*) HOME=/ ;; esac
export HOME
export FONTCONFIG_FILE=''${FONTCONFIG_FILE:-/etc/fonts/fonts.conf}
export XDG_CONFIG_DIRS=''${XDG_CONFIG_DIRS:-/etc}
export XDG_DATA_DIRS=''${XDG_DATA_DIRS:-/usr/share:/share}
export XLOCALEDIR=''${XLOCALEDIR:-/usr/share/X11/locale}
export XCURSOR_PATH=''${XCURSOR_PATH:-/usr/share/icons}
export XCURSOR_THEME=''${XCURSOR_THEME:-DMZ-White}
export NO_AT_BRIDGE=''${NO_AT_BRIDGE:-1}
export GDK_PIXBUF_MODULE_FILE=''${GDK_PIXBUF_MODULE_FILE:-/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache}
export GTK_A11Y=''${GTK_A11Y:-none}
# root's runtime directory is made by whatever needs it, a user's by loginwindow
if [ -z "$XDG_RUNTIME_DIR" ] && [ -n "$_pd_uid" ] && { [ "$_pd_uid" = 0 ] || [ -d "/var/run/user/$_pd_uid" ]; }; then
  export XDG_RUNTIME_DIR=/var/run/user/$_pd_uid
fi
if [ "$_pd_uid" = 0 ]; then PS1='# '; else PS1='$ '; fi
unset _pd_uid
EOF
    cat > $staging/etc/zshenv <<'EOF'
export PATH=''${PATH:-/bin:/sbin:/usr/bin:/usr/sbin}
export TERM=''${TERM:-vt220}
export SHELL=''${SHELL:-/bin/zsh}
export USER=''${USER:-''${USERNAME:-root}}
export LOGNAME=''${LOGNAME:-$USER}
[[ -n $HOME ]] || eval "HOME=~$USER"
[[ $HOME == /* ]] || HOME=/
export HOME
export FONTCONFIG_FILE=''${FONTCONFIG_FILE:-/etc/fonts/fonts.conf}
export XDG_CONFIG_DIRS=''${XDG_CONFIG_DIRS:-/etc}
export XDG_DATA_DIRS=''${XDG_DATA_DIRS:-/usr/share:/share}
export XLOCALEDIR=''${XLOCALEDIR:-/usr/share/X11/locale}
export XCURSOR_PATH=''${XCURSOR_PATH:-/usr/share/icons}
export XCURSOR_THEME=''${XCURSOR_THEME:-DMZ-White}
export NO_AT_BRIDGE=''${NO_AT_BRIDGE:-1}
export GDK_PIXBUF_MODULE_FILE=''${GDK_PIXBUF_MODULE_FILE:-/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache}
export GTK_A11Y=''${GTK_A11Y:-none}
if [[ -z $XDG_RUNTIME_DIR && ( $UID == 0 || -d /var/run/user/$UID ) ]]; then
  export XDG_RUNTIME_DIR=/var/run/user/$UID
fi
EOF
    cat > $staging/etc/zprofile <<'EOF'
test -r /etc/profile && . /etc/profile
# login does not make a runtime directory, the desktop's session does. A console or ssh login makes the
# same one loginwindow would, /var/run/user is sticky and world-writable for that (pd-dbus-launch)
if (( UID != 0 )) && [[ ! -w ''${XDG_RUNTIME_DIR:-/nonexistent} ]]; then
  XDG_RUNTIME_DIR=/var/run/user/$UID
  mkdir -m 700 $XDG_RUNTIME_DIR 2>/dev/null
  if [[ -O $XDG_RUNTIME_DIR && -w $XDG_RUNTIME_DIR ]]; then export XDG_RUNTIME_DIR; else unset XDG_RUNTIME_DIR; fi
fi
EOF
    cat > $staging/etc/zshrc <<'EOF'
# /etc/zshrc: interactive zsh setup for every user
[[ -o interactive ]] || return

# history, appended as commands run so concurrent shells keep each other's lines
HISTFILE=''${ZDOTDIR:-$HOME}/.zsh_history
HISTSIZE=10000
SAVEHIST=10000
setopt extended_history inc_append_history hist_ignore_dups hist_ignore_space hist_reduce_blanks
setopt interactive_comments no_beep

# emacs editing, plus what terminals send for the editing keys in either cursor-key mode
bindkey -e
bindkey '^?' backward-delete-char
bindkey '^H' backward-delete-char
bindkey '^[[3~' delete-char
bindkey '^[[3;5~' kill-word
bindkey '^[[2~' overwrite-mode
bindkey '^[[Z' reverse-menu-complete
bindkey '^[[5~' beginning-of-buffer-or-history
bindkey '^[[6~' end-of-buffer-or-history
autoload -Uz up-line-or-beginning-search down-line-or-beginning-search
zle -N up-line-or-beginning-search
zle -N down-line-or-beginning-search
for seq in '^[[A' '^[OA'; do bindkey $seq up-line-or-beginning-search; done
for seq in '^[[B' '^[OB'; do bindkey $seq down-line-or-beginning-search; done
for seq in '^[[D' '^[OD'; do bindkey $seq backward-char; done
for seq in '^[[C' '^[OC'; do bindkey $seq forward-char; done
for seq in '^[[H' '^[OH' '^[[1~' '^[[7~'; do bindkey $seq beginning-of-line; done
for seq in '^[[F' '^[OF' '^[[4~' '^[[8~'; do bindkey $seq end-of-line; done
for seq in '^[[1;5D' '^[[1;3D' '^[^[[D'; do bindkey $seq backward-word; done
for seq in '^[[1;5C' '^[[1;3C' '^[^[[C'; do bindkey $seq forward-word; done
unset seq

# colours for ls and grep, BSD and GNU-style tools alike
export CLICOLOR=1
export LS_COLORS='di=1;34:ln=1;36:so=1;35:pi=33:ex=1;32:bd=1;33:cd=1;33:su=37;41:sg=30;43:tw=30;42:ow=34;42'
ls --color=auto -d / >/dev/null 2>&1 && alias ls='ls --color=auto'
grep --color=auto -q x <<< x 2>/dev/null && alias grep='grep --color=auto'

# completion: menu selection, case-insensitive, coloured like ls
autoload -Uz compinit
# start from the dump made with the image, compinit rebuilds it when fpath has changed since
_zcompdump=''${ZDOTDIR:-$HOME}/.zcompdump
[[ -e $_zcompdump ]] || cp /usr/share/zsh/$ZSH_VERSION/zcompdump $_zcompdump 2>/dev/null
compinit -d $_zcompdump
unset _zcompdump
zmodload -i zsh/complist
zstyle ':completion:*' menu select
zstyle ':completion:*' matcher-list 'm:{a-zA-Z}={A-Za-z}'
zstyle ':completion:*' list-colors ''${(s.:.)LS_COLORS}
zstyle ':completion:*:descriptions' format '%B%d%b'

# the window title follows the directory, and names the command while it runs
if [[ $TERM == (xterm*|screen*|tmux*) ]]; then
  autoload -Uz add-zsh-hook
  _title_precmd() { print -Pn '\e]0;%n@%m: %~\a' }
  _title_preexec() { print -Pn '\e]0;%n@%m: '; print -rn -- $1; print -n '\a' }
  add-zsh-hook precmd _title_precmd
  add-zsh-hook preexec _title_preexec
fi

PROMPT='%F{green}%n@%m%f %B%F{blue}%1~%f%b %# '
EOF
    # configd writes the DHCP servers to /var/run/resolv.conf, as on macOS
    ln -sfn /var/run/resolv.conf $staging/etc/resolv.conf
    cat > $staging/etc/shells <<'EOF'
/bin/sh
/bin/zsh
EOF
    # the console runs getty, which runs login, as on macOS (launchd keeps it alive through
    # com.apple.getty). launchd reads no ttys file, so the entry only gives login its terminal type and
    # lets root log in on the console
    cat > $staging/etc/ttys <<'EOF'
#
# name	getty				type	status		comments
#
console	"/usr/libexec/getty std.9600"	vt100	on secure
EOF
    # getty's terminal settings. "ap" names the program that decides whether the console logs somebody in
    # without a password (the first person, while that account has none), see pd_autologin.c. No speed is
    # set, the console is not a modem line
    cat > $staging/etc/gettytab <<'EOF'
default:\
	:cb:ce:ck:lc:fd#1000:im=\r\n%s/%m (%h) (%t)\r\n\r\n:

std.9600|9600-baud:\
	:nc:ap=/usr/libexec/pd-autologin:
EOF
    mkdir -p $staging/System/Library/LaunchDaemons $staging/usr/libexec

    cat > $staging/usr/libexec/pd-set-hostname <<'EOF'
#!/bin/sh
if test -x /bin/hostname; then
    /bin/hostname puredarwin
fi
EOF
    cat > $staging/System/Library/LaunchDaemons/org.puredarwin.hostname.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.hostname</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-set-hostname</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/dev/console</string>
	<key>StandardErrorPath</key>
	<string>/dev/console</string>
</dict>
</plist>
EOF

    # the kernel log saver comes from the userland build, /etc/no-dmesg-save or pdlogsave=0 turn it off
    cat > $staging/System/Library/LaunchDaemons/org.puredarwin.dmesg-save.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.dmesg-save</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-dmesg-save</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
</dict>
</plist>
EOF

    cat > $staging/usr/libexec/pd-dbus-launch <<'EOF'
#!/bin/sh
# launchctl's system bootstrap empties /var/run at boot (empty_dir(_PATH_VARRUN)),
# so the /var/run/dbus dir created in the image is gone by the time we run and
# dbus-daemon fails to bind /var/run/dbus/system_bus_socket. Recreate it here.
# 1777 (sticky, world-writable) matches the image staging perms: dbus-daemon
# --system drops to the messagebus user after binding and needs to write its
# pidfile/socket here, and this project has no per-file chown yet. mkdir(2)
# drops the sticky bit like on macOS, so chmod sets it afterwards.
/bin/mkdir -p /var/run/dbus
/bin/chmod 1777 /var/run/dbus
# the per-user runtime directories: loginwindow makes one for a desktop session, a console or ssh login
# makes its own (/etc/zprofile), so the parent is sticky like /tmp
/bin/mkdir -p /var/run/user
/bin/chmod 1777 /var/run/user
# D-Bus refuses to spawn a bus without a machine ID, and glib looks for it at
# /etc/machine-id or the compiled-in $prefix/var/lib/dbus/machine-id - which for a
# store-prefixed glib is a path that does not exist in the guest. Without one
# every GTK client that touches D-Bus fails with "Cannot spawn a message bus
# without a machine-id", which is what broke xfconf init for xfwm4, xfce4-panel,
# xfdesktop and xfce4-appfinder. Generate it once, on first boot.
if ! test -s /etc/machine-id; then
    if test -x /bin/dbus-uuidgen; then
        /bin/dbus-uuidgen > /etc/machine-id
    fi
fi
/bin/mkdir -p /var/lib/dbus
if test -s /etc/machine-id && ! test -s /var/lib/dbus/machine-id; then
    /bin/cp /etc/machine-id /var/lib/dbus/machine-id
fi
if test -x /bin/dbus-daemon; then
    exec /bin/dbus-daemon --config-file=/share/dbus-1/system.conf
fi
exit 0
EOF
    cat > $staging/System/Library/LaunchDaemons/org.puredarwin.dbus.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.dbus</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-dbus-launch</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/dev/console</string>
	<key>StandardErrorPath</key>
	<string>/dev/console</string>
</dict>
</plist>
EOF

${lib.optionalString (rootFsType == "hfs") ''
    cat > $staging/usr/libexec/pd-root-remount <<'EOF'
#!/bin/sh
# The kernel mounts the root volume read-only and hfs.kext honors that
# (ext4.kext force-clears MNT_RDONLY instead, which is why the ext4 image
# never needed this). Classic Darwin does mount -uw / from /etc/rc.
# IOMediaBSDClient may not have published /dev/disk0s2 yet when this runs,
# so retry until the node shows up.
if test -x /bin/mount; then
    n=0
    while test ! -c /dev/disk0s2 -a ! -b /dev/disk0s2 -a $n -lt 50; do
        /bin/sleep 0.2
        n=$((n+1))
    done
    /bin/mount -t hfs -o update,rw /dev/disk0s2 /
fi
EOF
    cat > $staging/System/Library/LaunchDaemons/org.puredarwin.root-remount.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.root-remount</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-root-remount</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/dev/console</string>
	<key>StandardErrorPath</key>
	<string>/dev/console</string>
</dict>
</plist>
EOF
''}

    chmod 755 \
      $staging/usr/libexec/pd-set-hostname \
      $staging/usr/libexec/pd-dbus-launch
${lib.optionalString (rootFsType == "hfs") ''
    chmod 755 $staging/usr/libexec/pd-root-remount
''}
    cat > $staging/var/root/.profile <<'EOF'
test -r /etc/profile && . /etc/profile
EOF
    cat > $staging/var/root/.zprofile <<'EOF'
test -r /etc/zprofile && . /etc/zprofile
EOF
    cat > $staging/var/root/.zshrc <<'EOF'
test -r /etc/zshrc && . /etc/zshrc
EOF
    if [ -f "$staging/etc/i3/config.keycodes" ]; then
      mkdir -p "$staging/var/root/.config/i3"
      cp "$staging/etc/i3/config.keycodes" "$staging/var/root/.config/i3/config"
      chmod 755 "$staging/var/root/.config" "$staging/var/root/.config/i3"
      chmod 644 "$staging/var/root/.config/i3/config"
    elif [ -f "$staging/etc/i3/config" ]; then
      mkdir -p "$staging/var/root/.config/i3"
      cp "$staging/etc/i3/config" "$staging/var/root/.config/i3/config"
      chmod 755 "$staging/var/root/.config" "$staging/var/root/.config/i3"
      chmod 644 "$staging/var/root/.config/i3/config"
    fi
${lib.optionalString (defaultUser != null) ''
    # the first home starts from root's shell files, PD has no User Template
    home="$staging/Users/${defaultUser.name}"
    cp $staging/var/root/.profile $staging/var/root/.zprofile $staging/var/root/.zshrc "$home/"
    [ ! -d "$staging/var/root/.config" ] || cp -a "$staging/var/root/.config" "$home/"
    chmod 755 "$home"
''}${lib.optionalString autoLogin ''
    mkdir -p $staging/Library/Preferences
    cat > $staging/Library/Preferences/com.apple.loginwindow.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>autoLoginUser</key>
	<string>${defaultUser.name}</string>
</dict>
</plist>
EOF
    chmod 644 $staging/Library/Preferences/com.apple.loginwindow.plist
''}
    # admins run anything through sudo without a password
    if [ -e "$staging/usr/bin/sudo" ]; then
      mkdir -p $staging/etc/sudoers.d
      printf '%s\n' 'Defaults !lecture, !mail_badpass' 'root ALL=(ALL) ALL' '@includedir /etc/sudoers.d' > $staging/etc/sudoers
      printf '%s\n' '%admin ALL=(ALL) NOPASSWD: ALL' > $staging/etc/sudoers.d/admin
      chmod 440 $staging/etc/sudoers $staging/etc/sudoers.d/admin
      chmod 755 $staging/etc/sudoers.d
    fi
    # master.passwd stays root-only, as set where it is written
    chmod 644 \
      $staging/etc/passwd \
      $staging/etc/group \
      $staging/etc/profile \
      $staging/etc/zshenv \
      $staging/etc/zprofile \
      $staging/etc/zshrc \
      $staging/etc/shells \
      $staging/etc/ttys \
      $staging/etc/gettytab \
      $staging/var/root/.profile \
      $staging/var/root/.zprofile \
      $staging/var/root/.zshrc

    ${lib.optionalString (testAudioFile != null) ''
      cp ${testAudioFile} $staging/badapple.pcm
    ''}

    mkdir -p $staging/etc/ssl
    cp ${cacert}/etc/ssl/certs/ca-bundle.crt $staging/etc/ssl/cert.pem
    chmod 644 $staging/etc/ssl/cert.pem

    # Wine's crypt32 scans CRYPT_knownLocations for a root store and looks for
    # this path, not cert.pem, so without it the fallback finds no trust anchors.
    mkdir -p $staging/etc/ssl/certs
    ln -sf ../cert.pem $staging/etc/ssl/certs/ca-certificates.crt

    mkdir -p $staging/System/Library/CoreServices
    cat > $staging/System/Library/CoreServices/SystemVersion.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>ProductBuildVersion</key>
	<string>${pdRelease.build}</string>
	<key>ProductCopyright</key>
	<string>1983-2026 PureDarwin. All rights reserved.</string>
	<key>ProductName</key>
	<string>PureDarwin</string>
	<key>ProductUserVisibleVersion</key>
	<string>${pdRelease.release}</string>
	<key>ProductVersion</key>
	<string>${pdRelease.version}</string>
</dict>
</plist>
EOF
    chmod 644 $staging/System/Library/CoreServices/SystemVersion.plist

    # Xorg config selecting the PureDarwin GOP framebuffer driver. No input
    # autodetection (no udev/hal on PD); the driver reads its geometry live
    # from IOGOPFramebuffer, so no Modeline/resolution is needed here.
    mkdir -p $staging/etc/X11
    cat > $staging/etc/X11/xorg.conf <<'EOF'
Section "ServerFlags"
    Option "AutoAddDevices" "false"
    Option "AutoAddGPU"     "false"
    Option "AutoEnableDevices" "false"
    Option "DontVTSwitch"   "true"
    Option "AllowEmptyInput" "true"
EndSection

Section "Device"
    Identifier "GOP0"
    Driver     "puredarwingop"
EndSection

Section "Monitor"
    Identifier "Monitor0"
EndSection

Section "Screen"
    Identifier "Screen0"
    Device     "GOP0"
    Monitor    "Monitor0"
    DefaultDepth 24
EndSection

Section "InputDevice"
    Identifier "Mouse0"
    Driver     "puredarwininput"
    Option     "PDType" "mouse"
    Option     "Device" "/dev/usb_hid_mouse"
EndSection

Section "InputDevice"
    Identifier "Keyboard0"
    Driver     "puredarwininput"
    Option     "PDType" "keyboard"
    Option     "Device" "/dev/usb_hid_kbd"
EndSection

Section "ServerLayout"
    Identifier "Layout0"
    Screen     "Screen0"
    InputDevice "Mouse0" "CorePointer"
    InputDevice "Keyboard0" "CoreKeyboard"
EndSection
EOF
    chmod 644 $staging/etc/X11/xorg.conf

    for applet in \
      awk \
      chmod \
      clear \
      cmp \
      cp \
      date \
      dd \
      df \
      diff \
      du \
      env \
      expr \
      find \
      grep \
      gunzip \
      gzip \
      id \
      ln \
      ls \
      mkdir \
      mknod \
      more \
      mv \
      netcat \
      patch \
      printf \
      readlink \
      realpath \
      reset \
      rm \
      rmdir \
      sed \
      sort \
      stat \
      tar \
      touch \
      truncate \
      tty \
      which \
      whoami \
      xargs
    do
      ln -s toybox "$staging/bin/$applet"
    done
    # the rest of the configured toybox applets, only where no real command of that name is installed
    for applet in \
      basename cat cksum cut dirname echo false head hostname kill md5sum pwd seq sha1sum sha256sum sha512sum \
      sleep tail test timeout tr true uname uniq vi wc yes
    do
      [ -e "$staging/bin/toybox" ] || break
      if [ ! -e "$staging/bin/$applet" ] && [ ! -e "$staging/usr/bin/$applet" ] &&
         [ ! -e "$staging/sbin/$applet" ] && [ ! -e "$staging/usr/sbin/$applet" ]; then
        ln -s toybox "$staging/bin/$applet"
      fi
    done
    ln -s toybox "$staging/usr/bin/env"
    # /bin/sh is the userland launcher, it runs the shell /private/var/select/sh names, bash as on macOS
    mkdir -p "$staging/private/var/select"
    if [ -x "$staging/bin/bash" ]; then
      ln -sfn /bin/bash "$staging/private/var/select/sh"
    else
      ln -sfn /bin/zsh "$staging/private/var/select/sh"
    fi
    [ -e "$staging/bin/sh" ] || ln -sf zsh "$staging/bin/sh"

    # Scripts widely assume `#!/usr/bin/env foo` works, not just `/bin/foo`.
    ln -sf ../../bin/env "$staging/usr/bin/env"

    # macOS keeps these in /usr/bin (and chown, sysctl in /usr/sbin) where the image puts them in /bin; installers
    # and scripts such as Homebrew's name the /usr/bin path (/usr/bin/uname -m, /usr/bin/curl), so leave the link
    for tool in awk basename cut curl dirname false file find grep gzip head id mktemp printf readlink realpath \
      scp sed sftp sort ssh ssh-add ssh-agent ssh-keygen ssh-keyscan stat stty sw_vers tail tee touch tr true \
      uname uniq wc which xargs xz
    do
      if [ -e "$staging/bin/$tool" ] && [ ! -e "$staging/usr/bin/$tool" ]; then
        ln -s "../../bin/$tool" "$staging/usr/bin/$tool"
      fi
    done
    for tool in chown sysctl; do
      if [ -e "$staging/bin/$tool" ] && [ ! -e "$staging/usr/sbin/$tool" ]; then
        mkdir -p "$staging/usr/sbin"
        ln -s "../../bin/$tool" "$staging/usr/sbin/$tool"
      fi
    done

    # Create a cc compat for the image clang
    if [ -e "$staging/usr/bin/clang" ]; then
      ln -sf clang "$staging/usr/bin/cc"
    else
      ln -sf ../../bin/clang "$staging/usr/bin/cc"
    fi

    chmod 1777 \
      "$staging/private/tmp" \
      "$staging/private/var/tmp" \
      "$staging/private/tmp/.X11-unix"

    # dbus-daemon --system runs as the messagebus user (see system.conf's
    # <user>) after opening its listening socket, and needs to write its
    # pidfile/socket here post-setuid. This project has no chown mechanism
    # yet (no package assigns non-root file ownership), so - matching the
    # existing world-writable-sticky precedent for /tmp/var-tmp above -
    # this is 1777 rather than owned-by-messagebus 755, until real
    # per-file ownership support exists.
    chmod 1777 "$staging/var/run/dbus"

    chmod 700  $staging/var/root
    chmod 755  $staging/var/root/.cache
    chmod 755  $staging/var/empty
${lib.optionalString nixStore ''
    # header scripts carry build-host shebangs from patchShebangs, which would pull linux bash into /nix/store
    grep -rlZ '^#!/nix/store/' "$staging/usr/include" | xargs -0 -r sed -i '1s|^#!/nix/store/[^/]*/bin/|#!/bin/|'
    # the tree is a self-contained root that image-minimal boots without any /nix/store, so the
    # store paths its strings still name (compiler flags, __FILE__, config dirs) only drag build inputs in
    for hash in $(grep -rhoa '/nix/store/[a-z0-9]\{32\}-' "$staging" | cut -c12-43 | sort -u); do
      grep -rlZa "$hash" "$staging" | xargs -0 -r sed -i "s|$hash|eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee|g"
    done
''}
    runHook postInstall
  '';
  };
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
