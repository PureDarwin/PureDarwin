# perms.sh - the modes of the shared and root-only directories
# shellcheck shell=bash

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
