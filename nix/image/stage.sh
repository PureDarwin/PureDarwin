# stage.sh - a writable copy of the system tree, with the modes the store dropped and what this image adds
# shellcheck shell=bash

staging="$PWD/root-staging"
cp -a "$PD_SYSTEM_TREE" "$staging"
# the store strips write bits and special modes: u+w gives back the staged 644 and 755, the rest is set again
chmod -R u+w "$staging"
chmod 444  "$staging/etc/services" "$staging/etc/protocols"
# var/folders/pd holds the per-user folders confstr hands out: libSystem's dirhelper runs in each process, so
# the shared parent is sticky and world-writable like /tmp and each user makes their own
chmod 1777 "$staging/private/tmp" "$staging/private/var/tmp" "$staging/private/var/folders/pd" "$staging/private/tmp/.X11-unix" "$staging/var/run/dbus"
chmod 700  "$staging/var/root"
# the account files hold password hashes, the store left them world-readable
chmod 600 "$staging/etc/master.passwd"
for f in "$staging"/private/var/db/dslocal/nodes/Default/users/*.plist; do
  if [ -e "$f" ]; then chmod 600 "$f"; fi
done
for f in "$staging/etc/sudoers" "$staging"/etc/sudoers.d/*; do
  if [ -f "$f" ]; then chmod 440 "$f"; fi
done
if [ -n "$PD_BOOT_FILES_IN_TREE" ]; then
  mkdir -p "$staging/usr/standalone/PureDarwin"
  cp "$PD_XNU_LOADER/img/EFI/BOOT/$PD_EFI_BINARY" "$PD_KC/kernel" boot-args.txt "$staging/usr/standalone/PureDarwin/"
fi
if [ -n "$PD_AUX_LOAD" ]; then
  # pdkext load-aux maps the aux KC from where macOS keeps it
  mkdir -p "$staging/Library/KernelCollections"
  cp "$PD_KC/aux.kc" "$staging/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
  # PD_AUX_LOAD is space-separated bundle ids, one per line in the file
  printf '%s\n' $PD_AUX_LOAD > "$staging/etc/pdkext.load"
fi
if [ -n "$PD_ROOT_AUTHORIZED_KEYS" ]; then
  mkdir -p "$staging/var/root/.ssh"
  # PD_ROOT_AUTHORIZED_KEYS is one key per line
  printf '%s\n' "$PD_ROOT_AUTHORIZED_KEYS" > "$staging/var/root/.ssh/authorized_keys"
  chmod 700 "$staging/var/root/.ssh"
  chmod 600 "$staging/var/root/.ssh/authorized_keys"
fi
