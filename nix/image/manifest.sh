# manifest.sh - the finished ESP into the disk, a check of the X11 tools, and the install manifest
# shellcheck shell=bash

# Embed the completed ESP only after the optional ramdisk has been added.
dd if=esp.img of=$img bs=512 seek=$esp_start count=$esp_size conv=notrunc status=none

echo "Image X11 executables:"
for executable in Xvfb Xorg xeyes xterm i3 i3bar i3-msg startx dmenu; do
  found=
  for candidate in \
    "$PD_SYSTEM_TREE/bin/$executable" \
    "$PD_SYSTEM_TREE/usr/bin/$executable"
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
. "$PD_OWNERSHIP"
set_ownership "$staging"
if [ -d "$staging/private/var/empty" ]; then chmod 755 "$staging/private/var/empty"; fi
"$PD_PYTHON3" "$PD_INSTALL_MANIFEST" --root "$staging" --esp esp.img \
  --release "$PD_RELEASE" --version "$PD_VERSION" --build "$PD_BUILD" \
  --commit "$PD_SOURCE_REVISION"
FAKESCRIPT
