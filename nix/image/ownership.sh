# ownership.sh - owners and modes the store cannot keep, for the fakeroot shells to source
# shellcheck shell=bash

# set_ownership <root>, run after everything is given to root:
# the first home is its person's, the programs in setuid.txt are setuid. /Applications is root:admin 0755, not
# macOS's 0775: launchd starts an app's root XPC services only when every folder above them is root-only, so
# installing an app takes root (sudo, the installer), not just membership in admin
set_ownership() {
  local staging="$1"
  if [ -n "$PD_USER_NAME" ]; then
    local user_home="$staging/Users/$PD_USER_NAME"
    chown -hR "$PD_USER_UID:20" "$user_home"
    chmod -R u+rwX "$user_home"
    chmod 700 "$user_home/.cache" "$user_home/.cache/fontconfig"
  fi
  if [ -d "$staging/Applications" ]; then chgrp 80 "$staging/Applications"; chmod 755 "$staging/Applications"; fi
  # the setuid programs in PD_SETUID, real files in either layout (a store root has root-owned copies)
  while read -r path mode; do
    case $path in ''|'#'*) continue ;; esac
    if [ -f "$staging/$path" ] && [ ! -L "$staging/$path" ]; then chmod "$mode" "$staging/$path"; fi
  done < "$PD_SETUID"
}
