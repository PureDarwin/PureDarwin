#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Homebrew's seatbelt profile (extend/os/mac/sandbox.rb), run inside a PureDarwin VM: sh homebrew.sh
# It must compile, (to unix-socket ...) must be accepted, and its trailing (allow default) and unfiltered
# (deny file-write*) must not undo the filtered rules before them.
X=$(cd "$(dirname "$0")" && pwd)
H=$HOME
mkdir -p $H/ws $H/denied
echo secret > $H/denied/f; echo in > $H/ws/in.txt; rm -f $H/outside.txt
sed "s|HOMEDIR|$H|g" $X/homebrew.sb > $H/homebrew-test.sb
SB="sandbox-exec -f $H/homebrew-test.sb"
pass=0; fail=0
expect() {
	want=$1; shift
	out=$("$@" 2>&1)
	case "$out" in
	*"$want"*) echo "PASS [$want] $*"; pass=$((pass+1)) ;;
	*) echo "FAIL [$want] $* => $out"; fail=$((fail+1)) ;;
	esac
}
EPERM="Operation not permitted"
expect "puredarwin" $SB /bin/hostname
expect "in" $SB /bin/cat $H/ws/in.txt
expect "$EPERM" $SB /bin/cat $H/denied/f
expect "$EPERM" $SB /bin/sh -c "echo x > $H/outside.txt"
expect "ok" $SB /bin/sh -c "echo x > $H/ws/new.txt && echo ok"
expect "$EPERM" $SB /bin/sh -c "echo x > $H/ws/brew"
expect "ok" $SB /bin/sh -c "echo x > /dev/null && echo ok"
expect "profile refused" sandbox-exec -p "(version 1)(deny sysctl-write)(allow default)" /bin/true
expect "ok" sandbox-exec -p "(version 1)(deny network-outbound (to unix-socket))(allow default)" /bin/echo ok
echo "$pass passed, $fail failed"
[ $fail = 0 ]
