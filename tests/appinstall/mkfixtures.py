# mkfixtures.py - writes TestX.xip (a signed-less xar holding a bare cpio with TestX.app) and TestZ.zip (TestZ.app)
# for the install helper tests. usage: mkfixtures.py OUTDIR
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import hashlib, os, struct, sys, time, zipfile, zlib

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
SCRIPT = lambda n: ("#!/bin/sh\necho \"%s launched as uid $(id -u)\"\n" % n).encode()
PLIST = lambda n: ('<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>%s</string></dict></plist>\n' % n).encode()

def tree(name):
    return [(name + ".app", None, 0o755), (name + ".app/Contents", None, 0o755),
            (name + ".app/Contents/MacOS", None, 0o755), (name + ".app/Contents/MacOS/" + name, SCRIPT(name), 0o755),
            (name + ".app/Contents/Info.plist", PLIST(name), 0o644)]

def odc(entries):
    blob, ino = b"", 1
    for path, data, mode in entries + [("TRAILER!!!", b"", 0)]:
        isdir = data is None and path != "TRAILER!!!"
        data = b"" if data is None else data
        m = (0o040000 if isdir else 0o100000 if path != "TRAILER!!!" else 0) | mode
        name = path.encode() + b"\0"
        blob += b"070707" + b"%06o%06o%06o%06o%06o%06o%06o%011o%06o%011o" % (0, ino, m, 0, 0, 2 if isdir else 1, 0, int(time.time()), len(name), len(data)) + name + data
        ino += 1
    return blob

content = odc(tree("TestX"))
heap_ck = None
n = len(content)
toc_unc = ('<?xml version="1.0" encoding="UTF-8"?><xar><toc><checksum style="sha1"><offset>0</offset><size>20</size></checksum>'
           '<file id="1"><name>Content</name><type>file</type><data><offset>20</offset><length>%d</length><size>%d</size>'
           '<encoding style="application/octet-stream"/></data></file></toc></xar>' % (n, n)).encode()
toc = zlib.compress(toc_unc)
hdr = b"xar!" + struct.pack(">HHQQI", 28, 1, len(toc), len(toc_unc), 1)
open(os.path.join(out, "TestX.xip"), "wb").write(hdr + toc + hashlib.sha1(toc).digest() + content)

with zipfile.ZipFile(os.path.join(out, "TestZ.zip"), "w") as z:
    for path, data, mode in tree("TestZ"):
        zi = zipfile.ZipInfo(path + ("/" if data is None else ""))
        zi.external_attr = ((0o040000 if data is None else 0o100000) | mode) << 16
        z.writestr(zi, b"" if data is None else data)
