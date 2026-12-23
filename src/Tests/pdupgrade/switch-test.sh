#!/usr/bin/env bash
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# switch-test.sh - pdupgradehelper's switch, stopped after every rename in both directions, then finished or taken back,
# where that run is stopped after every rename too
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -DTEST_STOP -o "$t/h" "${1:-$here/../../Userspace/CLI/Disk/pdupgrade}"/*.c

both="Applications Library System bin etc lib sbin share usr"
old="applets.txt pd-xpc-dev"
new="run"
fresh() {
  rm -rf "$t/r"; mkdir -p "$t/r/.pd-upgrade/root" "$t/r/Users"; echo mine > "$t/r/Users/f"
  : > "$t/r/.pd-upgrade/switch"
  for n in $both $old; do mkdir "$t/r/$n"; echo old > "$t/r/$n/f"; done
  for n in $both $new; do mkdir "$t/r/.pd-upgrade/root/$n"; echo new > "$t/r/.pd-upgrade/root/$n/f"; done
  { for n in $both; do echo "both $n"; done; for n in $old; do echo "old $n"; done; for n in $new; do echo "new $n"; done; echo end; } > "$t/r/.pd-upgrade/switch"
}
# what the disk looks like, "old", "new" or anything else
look() {
  local want=$1 n
  [ "$("$t/h" state "$t/r")" = "$want" ] || { echo "state is $("$t/h" state "$t/r"), not $want"; return 1; }
  [ "$(cat "$t/r/Users/f")" = mine ] || return 1
  for n in $both; do [ "$(cat "$t/r/$n/f")" = "$want" ] || { echo "$n is not $want"; return 1; }; done
  if [ "$want" = old ]; then
    for n in $old; do [ -e "$t/r/$n/f" ] || return 1; done
    for n in $new; do [ ! -e "$t/r/$n" ] || return 1; done
  else
    for n in $old; do [ ! -e "$t/r/$n" ] || return 1; done
    for n in $new; do [ -e "$t/r/$n/f" ] || return 1; done
  fi
}
run() { local rc=0; STOP_AFTER=$1 "$t/h" "$2" "$t/r" || rc=$?; [ "$rc" = 0 ] || [ "$rc" = 99 ] || exit 1; return "$rc"; }
# a disk in the middle must not have launchd's folder, unless no name has moved
middle() { case $("$t/h" state "$t/r") in middle) [ ! -e "$t/r/sbin" ] || { echo "sbin is there in the middle"; exit 1; } ;; esac; }

fresh; look old; run -1 switch; look new; run -1 back; look old
cases=0
for start in switch back; do
  other=$([ $start = switch ] && echo back || echo switch)
  for ((i = 0; ; i++)); do
    for second in $start $other; do
      for ((j = 0; ; j++)); do
        fresh; [ $start = switch ] || run -1 switch
        if run $i $start; then break 3; fi
        middle
        all=0; if run $j $second; then all=1; fi
        middle
        for last in switch back; do
          cp -a "$t/r" "$t/keep"
          run -1 $last; look "$([ $last = switch ] && echo new || echo old)"
          rm -rf "$t/r"; mv "$t/keep" "$t/r"; cases=$((cases + 1))
        done
        [ $all = 0 ] || break
      done
    done
  done
  echo "$start: stopped at $i places"
done

# odd disks: refused before the first rename, and every file is where it was
refused() {
  local what=$1 cmd=$2 before rc=0
  before=$(cd "$t/r" && find . -printf '%p %y %i %l\n' | grep -v '^\./Previous System d' | sort)
  "$t/h" "$cmd" "$t/r" 2> "$t/err" || rc=$?
  [ "$rc" != 0 ] && [ "$rc" != 99 ] || { echo "$what: not refused"; exit 1; }
  [ "$before" = "$(cd "$t/r" && find . -printf '%p %y %i %l\n' | grep -v '^\./Previous System d' | sort)" ] ||
    { echo "$what: something moved"; exit 1; }
  echo "refused, $what: $(cat "$t/err")"
}
first=${both%% *}
fresh; mkdir "$t/r/$first/in"; ln -s "$first/in" "$t/r/Previous System"; refused "Previous System is a link into a folder that moves" switch
fresh; ln -s . "$t/r/Previous System"; refused "Previous System is a link to the top" switch
fresh; echo x > "$t/r/Previous System"; refused "Previous System is a file" switch
fresh; mv "$t/r/.pd-upgrade" "$t/r/$first/w"; ln -s "$first/w" "$t/r/.pd-upgrade"; refused ".pd-upgrade is a link into a folder that moves" switch
fresh; mv "$t/r/.pd-upgrade/root" "$t/r/$first/w"; ln -s "../$first/w" "$t/r/.pd-upgrade/root"; refused "the stage is a link into a folder that moves" switch
for own in . .. .pd-upgrade "Previous System" a/b; do
  fresh; sed -i "1i old $own" "$t/r/.pd-upgrade/switch"; refused "the list names $own" switch
done
fresh; run -1 switch; mv "$t/r/Previous System" "$t/r/$first/p"; ln -s "$first/p" "$t/r/Previous System"; refused "back, Previous System is a link" back
echo "ok, $cases cases"
