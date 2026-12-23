#!/usr/bin/env bash
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# table-test.sh - pdupgradehelper's partition table changes, stopped after every sector that is written. The kernel reads
# the first header alone, so that one has to name a whole table every time, the old one or the new one
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=${1:-$here/../../Userspace/CLI/Disk/pdupgrade}
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -DTEST_STOP -o "$t/h" "$src"/*.c
cat > "$t/look.py" <<'PY'
# the partitions as the kernel finds them, or an error
import struct, sys, zlib
f = open(sys.argv[1], "rb"); f.seek(0, 2); last = f.tell() // 512 - 1
def table(at):
    f.seek(at * 512); h = bytearray(f.read(512))
    if h[:8] != b"EFI PART": return None
    n = struct.unpack_from("<I", h, 12)[0]; c = struct.unpack_from("<I", h, 16)[0]; h[16:20] = b"\0" * 4
    if zlib.crc32(h[:n]) != c: return None
    lba, cnt, sz, tc = struct.unpack_from("<QIII", h, 72); f.seek(lba * 512); t = f.read(cnt * sz)
    if zlib.crc32(t) != tc: return None
    e = [t[i * sz:(i + 1) * sz] for i in range(cnt)]
    p = [(i + 1, x[:16].hex()[:8], *struct.unpack_from("<QQ", x, 32), x[56:128].decode("utf-16le").rstrip("\0")) for i, x in enumerate(e) if any(x[:16])]
    s = sorted((x[2], x[3]) for x in p)
    assert all(a[1] < b[0] for a, b in zip(s, s[1:])), "partitions overlap"
    assert all(b <= struct.unpack_from("<Q", h, 48)[0] for a, b in s), "a partition goes past the end"
    return p, lba, struct.unpack_from("<Q", h, 32)[0]
a = table(1)
if a is None: sys.exit("the first table is not whole")
if len(sys.argv) > 2:
    b = table(last)
    assert b and b[0] == a[0] and a[1] == 2 and a[2] == last and b[1] == last - 32, "the tables are not in order"
print(a[0])
PY
look() { python3 -I "$t/look.py" "$@"; }
# a disk like one a smaller image was written to: its second table is in the middle
fresh() {
  rm -f "$t/d"; truncate -s 200M "$t/d"
  sfdisk -q "$t/d" >/dev/null <<S
label: gpt
start=2048, size=8192, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="EFI System Partition"
start=10240, size=81920, type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="Darwin ext4 Root"
S
  truncate -s 800M "$t/d"
}
try() { # STOP COMMAND...
  local stop=$1 rc=0; shift
  STOP_AFTER=$stop "$t/h" table "$@" > "$t/out" || rc=$?
  [ $rc = 0 ] || [ $rc = 99 ] || exit 1
  return $rc
}
fresh; first=$(look "$t/d"); echo "before: $first"
"$t/h" table gap "$t/d"
cp --sparse=always "$t/d" "$t/start"; try -1 settle "$t/d"; cmp "$t/d" "$t/start"
ops=("add $t/d PDEFI efi 30 PDUpgrade linux 0" "type $t/d 1 data")
total=0
for k in 0 1; do
  fresh; [ $k = 0 ] || try -1 ${ops[0]}
  old=$(look "$t/d"); cp --sparse=always "$t/d" "$t/start"
  for ((i = 0; ; i++)); do
    cp --sparse=always "$t/start" "$t/d"
    all=0; if try $i ${ops[$k]}; then all=1; fi
    now=$(look "$t/d")
    [ $all = 0 ] || { look "$t/d" order; break; }
    # the uuids are random, so new is anything that is not old
    [ "$now" = "$old" ] || [ $i -gt 32 ] || { echo "changed early at $i"; exit 1; }
    cp --sparse=always "$t/d" "$t/cut"
    for ((j = 0; ; j += 5)); do
      cp --sparse=always "$t/cut" "$t/d"
      ok=0; if try $j settle "$t/d"; then ok=1; fi
      [ "$(look "$t/d")" = "$now" ] || { echo "settle changed the partitions, cut $i $j"; exit 1; }
      total=$((total + 1))
      [ $ok = 0 ] || { [ "$now" = "$old" ] && [ $k = 0 ] || look "$t/d" order > /dev/null; break; }
    done
  done
  echo "${ops[$k]%% *}: stopped at $i places"
done
sfdisk -V "$t/d" 2>&1 | head -5
echo "ok, $total cases"
