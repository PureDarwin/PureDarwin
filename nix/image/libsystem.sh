# libsystem.sh - the /usr/lib names that lead to libSystem and the other /lib dylibs
# shellcheck shell=bash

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

for compat in libSystem libc libm libpthread libdl libinfo; do
  ln -sf libSystem.B.dylib "$staging/usr/lib/$compat.dylib"
done
# libresolv and libbsm are built into libSystem, clients linked against the separate
# macOS dylibs find their symbols through these names
for compat in libresolv.9 libresolv libbsm.0 libbsm; do
  ln -sf libSystem.B.dylib "$staging/usr/lib/$compat.dylib"
done
