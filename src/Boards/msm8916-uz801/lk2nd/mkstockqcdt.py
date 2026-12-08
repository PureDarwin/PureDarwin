# mkstockqcdt.py - gives lk2nd.img a qcdt v2 table with the board ids stock aboot knows, all on one lk2nd dtb
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

# usage: mkstockqcdt.py stock-qcdt-ids.txt lk2nd.img out.img
# stock aboot only boots an image whose qcdt has an entry for its board, lk2nd's own v2 table has none
# aboot matches platform, variant and subtype exactly and takes the nearest lower soc_rev, so every
# combination of the values seen across stock builds is listed, sticks need not be known one by one.
# v2 because older stock aboots predate v3, the v3 pmic fields were all zero anyway
import struct
import sys

ids_path, lk_path, out_path = sys.argv[1:4]
seen = [tuple(int(x, 16) for x in line.split()[:4]) for line in open(ids_path)
        if line.strip() and not line.startswith('#')]
plats = sorted({e[0] for e in seen})
vars_ = sorted({e[1] for e in seen})
subs = sorted({e[2] for e in seen})
ids = [(p, v, s, 0) for p in plats for v in vars_ for s in subs]
lk = open(lk_path, 'rb').read()


def page(n, ps):
    return (n + ps - 1) // ps * ps


ks, ka, rs, ra, ss, sa, ta, ps, dts = struct.unpack('<9I', lk[8:44])
doff = ps + page(ks, ps) + page(rs, ps) + page(ss, ps)
q = lk[doff:doff + dts]
assert q[:4] == b'QCDT'
_, ver, n = struct.unpack('<4sII', q[:12])
assert ver == 2

# lk2nd's dtb for msm8916 (0xce) mtp (variant 8) subtype 0 is enough for aboot to hand over
dtb = None
for k in range(n):
    plat, var, sub, rev, off, ln = struct.unpack('<6I', q[12 + k * 24:36 + k * 24])
    if (plat, var, sub) == (0xce, 8, 0):
        dtb = q[off:off + ln]
        break
assert dtb and dtb[:4] == b'\xd0\x0d\xfe\xed'

head = 12 + len(ids) * 24 + 4
dtb_off = page(head, ps)
table = struct.pack('<4sII', b'QCDT', 2, len(ids))
table += b''.join(struct.pack('<6I', *e, dtb_off, len(dtb)) for e in ids) + b'\0' * 4
section = table.ljust(dtb_off, b'\0') + dtb
section = section.ljust(page(len(section), ps), b'\0')

hdr = bytearray(lk[:ps])
struct.pack_into('<I', hdr, 40, len(section))
body = lk[ps:ps + page(ks, ps) + page(rs, ps) + page(ss, ps)]
open(out_path, 'wb').write(bytes(hdr) + body + section)
