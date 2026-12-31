#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Runs each test translated and natively and compares what they print.
# usage: compare.sh [-n rounds] [-t seconds] test...
# The rounds of a test run at the same time, which also shakes out timing bugs.
cd "$(dirname "$0")" || exit 1
rounds=1 limit=30
while getopts n:t: o; do
  case $o in
  n) rounds=$OPTARG ;;
  t) limit=$OPTARG ;;
  *) exit 64 ;;
  esac
done
shift $((OPTIND - 1))
guest=arm64 host=x86_64
[ "$(uname -m)" = arm64 ] && guest=x86_64 host=arm64
tmp=$(mktemp -d /tmp/compare.XXXXXX)
bad=0
one() {
  # by name, so that a kernel without the exec hook will do
  ../runtime ./$guest/$1 > $tmp/$1.$2 2>&1 &
  pid=$!
  (
    i=0
    while [ $i -lt $limit ]; do
      sleep 1
      i=$((i + 1))
      kill -0 $pid 2> /dev/null || exit 0
    done
    echo "still running after $limit seconds" >> $tmp/$1.$2
    kill -9 $pid
  ) > /dev/null 2>&1 &
  wait $pid
}
for t in "$@"; do
  ./$host/$t > $tmp/$t.native 2>&1
  r=1
  pids=
  while [ $r -le $rounds ]; do
    one $t $r &
    pids="$pids $!"
    r=$((r + 1))
  done
  wait $pids
  same=0 r=1 shown=
  while [ $r -le $rounds ]; do
    if cmp -s $tmp/$t.native $tmp/$t.$r; then
      same=$((same + 1))
    elif [ -z "$shown" ]; then
      shown=1
      diff $tmp/$t.native $tmp/$t.$r | head -20
    fi
    r=$((r + 1))
  done
  echo "$t: $same of $rounds match"
  [ $same = $rounds ] || bad=1
done
rm -rf $tmp
exit $bad
