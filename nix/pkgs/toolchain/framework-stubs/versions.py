# versions.py - fails when a system library's compatibility version is unset or lower than the one macOS apps were linked with
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# usage: versions.py versions.txt ROOT...
# MacPorts takes a program for broken when a library is older than the version the program recorded, and rebuilds it.
import os, struct, sys


def dylib_id(path):
    """install name, compatibility and current version of a thin 64-bit dylib, None for any other file"""
    with open(path, "rb") as f:
        head = f.read(32)
        if len(head) < 32 or head[:4] != b"\xcf\xfa\xed\xfe" or head[12] != 6:
            return None
        count, size = struct.unpack_from("<II", head, 16)
        cmds = f.read(size)
    at = 0
    for _ in range(count):
        cmd, length = struct.unpack_from("<II", cmds, at)
        if cmd == 0xD:
            name, _, current, compat = struct.unpack_from("<IIII", cmds, at + 8)
            return cmds[at + name:at + length].split(b"\0")[0].decode(), compat, current
        at += length
    return None


def number(text):
    a, b, c = (text.split(".") + ["0", "0"])[:3]
    return int(a) << 16 | int(b) << 8 | int(c)


def text(n):
    return "%d.%d.%d" % (n >> 16, n >> 8 & 255, n & 255)


recorded, bad, seen = {}, [], 0
for line in open(sys.argv[1]).read().splitlines():
    if line and not line.startswith("#"):
        version, name = line.split()
        recorded[name] = number(version)
for root in sys.argv[2:]:
    for d, _, files in os.walk(root):
        for f in sorted(files):
            path = os.path.join(d, f)
            found = None if os.path.islink(path) else dylib_id(path)
            if not found or not found[0].startswith(("/System/Library/", "/usr/lib/")):
                continue
            name, compat, current = found
            seen += 1
            # one that is not in the list needs some version, 0.0.0 passes only where macOS has it too
            want = recorded.get(name, 1)
            if compat < want:
                bad.append("%s has compatibility version %s, apps want %s" % (name, text(compat), text(want) if name in recorded else "one"))
            elif current < compat:
                bad.append("%s has current version %s, below its compatibility version %s" % (name, text(current), text(compat)))
if bad:
    sys.exit("\n".join(["library versions, see nix/pkgs/toolchain/framework-stubs/versions.py"] + sorted(set(bad))))
print("%d libraries have the versions apps expect" % seen)
