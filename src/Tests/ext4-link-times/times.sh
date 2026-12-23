#!/bin/sh
# times.sh make|check DIR - adding, moving and removing a second name must leave a file's mtime alone, and move its ctime
# make tests it in DIR, check looks again after DIR's filesystem was unmounted and mounted
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
set -u
cd "$2" || exit 2
OLD=946684800 bad=0
export TZ=UTC
mtime() { stat -f %m "$1"; }
ctime() { stat -f %c "$1"; }
look() {
	m=$(mtime "$2")
	if [ "$m" = $OLD ]; then echo "ok   $1"; else echo "FAIL $1: mtime $m, not $OLD"; bad=1; fi
}
# a file from the year 2000 with a ctime of over a second ago
file() { echo data > "$1"; touch -t 200001010000 "$1"; sleep 2; }

if [ "$1" = make ]; then
	file a; c=$(ctime a); ln a a2; look "ln" a
	if [ "$(ctime a)" -gt "$c" ]; then echo "ok   ln moves the ctime"; else echo "FAIL ln leaves the ctime"; bad=1; fi
	file b; ln b b2; touch -t 200001010000 b; sleep 2; c=$(ctime b); rm b2; look "rm of a second name" b
	if [ "$(ctime b)" -gt "$c" ]; then echo "ok   rm moves the ctime"; else echo "FAIL rm leaves the ctime"; bad=1; fi
	file c; mv c c2; look "mv" c2
	file d; ln d d2; touch -t 200001010000 d; echo new > d3; mv d3 d2; look "a second name replaced by mv" d
	mkdir e; touch -t 200001010000 e; touch e/f
	if [ "$(mtime e)" != $OLD ]; then echo "ok   a folder's mtime moves with a new name"; else echo "FAIL a folder's mtime stays"; bad=1; fi
	touch -t 200001010000 a; echo more >> a
	if [ "$(mtime a2)" != $OLD ]; then echo "ok   a write moves the mtime"; else echo "FAIL a write leaves the mtime"; bad=1; fi
	file g; ln g g2
	sync
else
	for f in b c2 d g g2; do look "$f after a mount" $f; done
fi
echo "result $bad"
exit $bad
