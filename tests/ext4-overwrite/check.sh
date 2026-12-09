#!/bin/sh
# check.sh - runs overwrite.sh in a guest, stops the VM hard before the periodic sync and checks the disk
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# check.sh SSH-COMMAND QEMU-PID IMAGE[?offset=BYTES], with debugfs and e2fsck on the PATH
set -u
here=$(dirname "$0")
ssh_cmd=$1 pid=$2 img=$3
dir=/var/tmp/ext4-overwrite
$ssh_cmd "cat > /var/tmp/overwrite.sh" < "$here/overwrite.sh" || exit 2
out=$($ssh_cmd "sh /var/tmp/overwrite.sh $dir")
echo "$out" | grep -v '^ok'
sleep 3
kill "$pid"
while kill -0 "$pid" 2>/dev/null; do sleep 1; done
fail=0
echo "$out" | grep -q '^EXT4OW result 0' || fail=1
for f in rename.new rename.old trunc.old; do
	want=$(echo "$out" | awk -v f=$f '$2 == "want" && $3 == f { print $4, $5 }')
	got=$(debugfs -R "dump $dir/$f /dev/stdout" "$img" 2>/dev/null | cksum | awk '{ print $1, $2 }')
	if [ -n "$want" ] && [ "$want" = "$got" ]; then echo "ok   $f on disk"; else echo "FAIL $f on disk: want $want got $got"; fail=1; fi
done
# replay the journal on a copy of the partition
copy=$(mktemp)
case $img in
*\?offset=*) dd if="${img%%\?*}" of="$copy" bs=4M iflag=skip_bytes skip="${img##*offset=}" conv=sparse status=none ;;
*) cp --sparse=always "$img" "$copy" ;;
esac
e2fsck -fy -E journal_only "$copy" > /dev/null 2>&1
if e2fsck -fn "$copy" > "$copy.log" 2>&1; then echo "ok   e2fsck"; else echo "FAIL e2fsck"; grep -v '^Pass\|^e2fsck' "$copy.log" | head -20; fail=1; fi
rm -f "$copy" "$copy.log"
echo "result $fail"
exit $fail
