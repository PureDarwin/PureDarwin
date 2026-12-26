# runtime-only.sh - an image without developerFiles: headers, static libraries and build leftovers go
# shellcheck shell=bash

rm -rf "$staging/usr/include" "$staging/usr/local/include" "$staging/include" "$staging/pd-xpc-dev" \
  "$staging/AppleInternal" "$staging/System/Library/Frameworks/Kernel.framework" "$staging/ninja.log" \
  "$staging/applets.txt" "$staging/lib/pkgconfig" "$staging/usr/lib/pkgconfig" "$staging/usr/share/pkgconfig" \
  "$staging/share/aclocal" "$staging/usr/share/aclocal"
# other shells' completions, zsh keeps its own
rm -rf "$staging/usr/share/bash-completion" "$staging/usr/share/fish"
find "$staging/System/Library" "$staging/usr/lib" "$staging/lib" -depth \
  \( -name Headers -o -name PrivateHeaders -o -name Modules -o -name '*.swiftmodule' \) -exec rm -rf {} +
find "$staging/usr/lib" "$staging/lib" \( -name '*.a' -o -name '*.la' -o -name '*.tbd' -o -name '*.h' \) -delete
# links.sh names a compiler whether or not there is one
for tool in cc c++; do
  link="$staging/usr/bin/$tool"
  if [ -L "$link" ] && [ ! -e "$link" ]; then rm "$link"; fi
done
