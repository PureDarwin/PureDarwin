# whatis.sh - the mandoc.db indexes for whatis and apropos, built over the staged man pages
# shellcheck shell=bash

# The image's tree is read-only at run time (/nix/store in a store layout), so the
# databases are made here with the build host's makewhatis, not by the user later.
for mandir in "$staging/usr/share/man" "$staging/share/man"; do
  [ -d "$mandir" ] || continue
  "$PD_MAKEWHATIS" -T utf8 "$mandir"
done
