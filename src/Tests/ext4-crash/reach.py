#!/usr/bin/env python3
# reach.py IMG... - every inode in use has to be reachable from the root. e2fsck -fn does not see directories that
# only have each other as parents. Reads with debugfs and dumpe2fs, the journal has to be replayed before
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import re, subprocess, sys

def run(*args, text=None):
    return subprocess.run(args, input=text, capture_output=True, text=True, errors="replace").stdout

def used(img):
    out = run("dumpe2fs", img)
    head = dict(re.findall(r"^([A-Z][^:\n]*):\s+(.+)$", out, re.M))
    free = set()
    for line in re.findall(r"^  Free inodes: *(.*)$", out, re.M):
        for r in filter(None, line.split(", ")):
            a, _, b = r.partition("-")
            free.update(range(int(a), int(b or a) + 1))
    count, free_count = int(head["Inode count"]), int(head["Free inodes"])
    if len(free) != free_count:
        raise SystemExit(f"{img}: {free_count} free inodes counted, {len(free)} listed, was the journal replayed?")
    # the orphan file has no name, it belongs to the file system
    skip = {int(head[k]) for k in ("Orphan file inode",) if k in head}
    return set(range(int(head.get("First inode", 11)), count + 1)) - free - skip

def walk(img):
    seen, level = {2}, [2]
    while level:
        out = run("debugfs", "-f", "-", img, text="".join(f"ls -p <{i}>\n" for i in level))
        level = []
        for ino, mode in re.findall(r"^/(\d+)/(\d+)/\d+/\d+/.*/\d*/$", out, re.M):
            ino = int(ino)
            if ino and ino not in seen:
                seen.add(ino)
                if int(mode, 8) & 0o170000 == 0o040000:
                    level.append(ino)
    return seen

bad = 0
for img in sys.argv[1:]:
    want, seen = used(img), walk(img)
    lost = sorted(want - seen)
    print(f"{img}: {len(want)} inodes in use, {len(lost)} without a way from the root{': ' + ' '.join(map(str, lost[:12])) if lost else ''}")
    bad |= bool(lost)
sys.exit(bad)
