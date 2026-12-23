# extras.sh - what this image adds to the staged root: the boot files, the aux KC and root's ssh keys
# shellcheck shell=bash

# a store root has them in its generation
if [ -n "$PD_BOOT_FILES_IN_TREE" ] && [ -z "$PD_NIX_STORE" ]; then
  mkdir -p "$staging/usr/standalone/PureDarwin"
  cp "$PD_XNU_LOADER/img/EFI/BOOT/$PD_EFI_BINARY" "$PD_KC/kernel" boot-args.txt "$staging/usr/standalone/PureDarwin/"
fi
if [ -n "$PD_AUX_LOAD" ]; then
  # pdkext load-aux maps the aux KC from where macOS keeps it. A store root links to its generation's
  if [ -z "$PD_NIX_STORE" ]; then
    mkdir -p "$staging/Library/KernelCollections"
    cp "$PD_KC/aux.kc" "$staging/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
  fi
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
