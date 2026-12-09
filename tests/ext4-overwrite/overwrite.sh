#!/bin/sh
# overwrite.sh - replaces files the ways tools do in the guest, and leaves three unsynced for check.sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
d=${1:-/var/tmp/ext4-overwrite}
rm -rf "$d" && mkdir -p "$d" && cd "$d" || exit 2
fail=0
chk() {
	if cmp -s "$1" "$2"; then echo "ok   $3"; else echo "FAIL $3"; fail=1; fi
}
# mk NAME BYTES SEED: a file of BYTES bytes that differs for each SEED
mk() {
	awk -v n="$2" -v s="$3" 'BEGIN { srand(s); while (n > 0) { l = sprintf("%d %d %f\n", s, n, rand());
	    if (length(l) > n) l = substr(l, 1, n); printf "%s", l; n -= length(l) } }' > "$1"
}
for sz in 5 5000 70000 600000; do
	mk old $sz 1; mk new $((sz / 2 + 3)) 2; mk big $((sz * 2)) 3
	cp old a; cat new > a; chk a new "cat over $sz"
	cp old a; cp new a; chk a new "cp over $sz"
	cp old a; cp big a; chk a big "cp over, growing $sz"
	cp old a; : > a; cat new >> a; chk a new "truncate then append $sz"
	cp old a; cp new a.tmp; mv a.tmp a; chk a new "rename over $sz"
	cp old a; exec 3< a; cp new a.tmp; mv a.tmp a; chk a new "rename over an open file $sz"; exec 3<&-
	cp old a; exec 3< a; cat new > a; chk a new "cat over an open file $sz"; exec 3<&-
	cp old a; cat a > /dev/null; rm a; cp new a; chk a new "unlink then create $sz"
	mkdir -p x; cp old x/a; cp new a; tar -cf n.tar a; (cd x && tar -xf ../n.tar); chk x/a new "tar over $sz"
	cp old a; dd if=new of=a conv=notrunc 2>/dev/null; dd if=old of=tail bs=1 skip=$((sz / 2 + 3)) 2>/dev/null
	cat new tail > want; chk a want "write in place $sz"
done
rm -f old new big a a.tmp tail want n.tar; rm -rf x
sync
# replacements check.sh reads back from the disk, nothing syncs them
mk r1 26840 11; mk r2 1692304 12; mk r3 70000 13
cp r1 rename.new; cp r1 rename.old; cp r2 trunc.old; sync
cp r1 rename.new.tmp; cp r3 rename.new.tmp; mv rename.new.tmp rename.new
cat r2 > rename.tmp; mv -f rename.tmp rename.old
cat r3 > trunc.old
sum() { cksum "$1" | awk '{ print $1, $2 }'; }
echo "EXT4OW want rename.new $(sum r3)"
echo "EXT4OW want rename.old $(sum r2)"
echo "EXT4OW want trunc.old $(sum r3)"
echo "EXT4OW result $fail"
exit $fail
