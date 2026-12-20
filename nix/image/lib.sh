# lib.sh - helpers the system tree steps share, sourced first
# shellcheck shell=bash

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
