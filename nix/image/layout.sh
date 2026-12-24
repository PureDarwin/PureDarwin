# layout.sh - the packages copied in, the directory skeleton and the macOS /private layout
# shellcheck shell=bash

copyPackage "$PD_BASE_SYSTEM"
for package in $PD_EXTRA_PACKAGES; do
  copyPackage "$package"
done
# /usr/share/licenses, from the licence set of the packages above
copyPackage "$PD_LICENCES"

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
  link="$staging/${tmpdir%%:*}"
  target="${tmpdir#*:}"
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

# mke2fs -d (the ext4 step) silently drops genuinely-empty
# directories when populating the image
touch "$staging/var/run/dbus/.keep"

# glib's gdb scripts lie under its own store path, which would keep glib and the python they name in the closure
rm -rf "$staging/share/gdb/auto-load/nix"
