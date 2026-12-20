# ownership.sh - owners and modes the store cannot keep, for the fakeroot shells to source
# shellcheck shell=bash

# set_ownership <root>, run after everything is given to root:
# the first home is its person's, sudo is setuid. /Applications is root:admin 0755, not macOS's 0775: launchd
# starts an app's root XPC services only when every folder above them is root-only, so installing an app
# takes root (sudo, the installer), not just membership in admin
set_ownership() {
  local staging="$1"
  if [ -n "$PD_USER_NAME" ]; then
    chown -R "$PD_USER_UID:20" "$staging/Users/$PD_USER_NAME"
  fi
  if [ -d "$staging/Applications" ]; then chgrp 80 "$staging/Applications"; chmod 755 "$staging/Applications"; fi
  if [ -f "$staging/usr/bin/sudo" ]; then chmod 4755 "$staging/usr/bin/sudo"; fi
  # login is setuid root as on macOS: terminals such as Alacritty start the shell with login -flp, which
  # quietly does nothing without root
  if [ -f "$staging/usr/bin/login" ]; then chmod 4555 "$staging/usr/bin/login"; fi
  # top is setuid root as Apple ships it (INSTALL_MODE_FLAG 04555), task_for_pid on other processes needs root
  if [ -f "$staging/usr/bin/top" ]; then chmod 4555 "$staging/usr/bin/top"; fi
  if [ -n "$PD_NIX_STORE" ]; then
    if [ -f "$staging/usr/local/bin/sudo" ]; then chmod 4755 "$staging/usr/local/bin/sudo"; fi
  fi
}
