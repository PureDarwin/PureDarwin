#!/usr/bin/env python3
# pdcrashes.py - groups .ips crash reports by signature, with counts, dates and affected apps
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import argparse
import glob
import hashlib
import json
import os
import sys

SYSTEM_PREFIXES = ("/System/", "/usr/lib/", "/usr/libexec/", "/Library/Apple/")


def load(path):
    with open(path) as f:
        text = f.read()
    nl = text.find("\n")
    try:
        json.loads(text[:nl])
        return json.loads(text[nl + 1:])
    except ValueError:
        return json.loads(text)


def frame_key(fr, images):
    idx = fr.get("imageIndex", -1)
    img = images[idx] if 0 <= idx < len(images) else {}
    name = img.get("name", "???")
    sym = fr.get("symbol")
    if sym:
        return "%s`%s" % (name, sym)
    # unsymbolicated system code moves with every build, drop the offset
    if img.get("path", "").startswith(SYSTEM_PREFIXES) or not img:
        return "%s`???" % name
    return "%s+0x%x" % (name, fr.get("imageOffset", 0))


def signature(body, depth):
    ex = body.get("exception", {})
    images = body.get("usedImages", [])
    threads = body.get("threads", [])
    crashed = next((t for t in threads if t.get("triggered")), threads[0] if threads else {})
    frames = [frame_key(f, images) for f in crashed.get("frames", [])[:depth]]
    kind = ex.get("type", "?") + ("/" + ex["signal"] if ex.get("signal") else "")
    return kind, frames


def default_dirs():
    dirs = ["/Library/Logs/DiagnosticReports"]
    dirs += glob.glob("/Users/*/Library/Logs/DiagnosticReports")
    home = os.path.expanduser("~/Library/Logs/DiagnosticReports")
    if home not in dirs:
        dirs.append(home)
    return dirs


def main():
    ap = argparse.ArgumentParser(description="Cluster PureDarwin crash reports by signature")
    ap.add_argument("paths", nargs="*", help="report files or directories, the DiagnosticReports folders by default")
    ap.add_argument("-n", "--frames", type=int, default=5, help="crashing thread frames in the signature")
    ap.add_argument("-j", "--json", action="store_true", help="JSON output")
    a = ap.parse_args()

    files = []
    for p in a.paths or default_dirs():
        if os.path.isdir(p):
            files += glob.glob(os.path.join(p, "*.ips"))
        elif os.path.isfile(p):
            files.append(p)

    clusters = {}
    for f in sorted(set(files)):
        try:
            body = load(f)
        except (OSError, ValueError):
            sys.stderr.write("pdcrashes: skipping %s\n" % f)
            continue
        kind, frames = signature(body, a.frames)
        sig = kind + " | " + " < ".join(frames)
        c = clusters.setdefault(sig, {
            "id": hashlib.sha1(sig.encode()).hexdigest()[:10], "exception": kind, "frames": frames,
            "count": 0, "apps": {}, "firstSeen": None, "lastSeen": None, "example": f, "reports": [],
        })
        when = body.get("captureTime", "")
        app = body.get("procName", "?")
        c["count"] += 1
        c["apps"][app] = c["apps"].get(app, 0) + 1
        c["reports"].append(f)
        if c["firstSeen"] is None or when < c["firstSeen"]:
            c["firstSeen"] = when
        if c["lastSeen"] is None or when >= c["lastSeen"]:
            c["lastSeen"], c["example"] = when, f

    out = sorted(clusters.values(), key=lambda c: (-c["count"], c["lastSeen"] or ""))
    if a.json:
        json.dump({"reports": len(files), "clusters": out}, sys.stdout, indent=1)
        sys.stdout.write("\n")
        return

    print("%d reports, %d clusters" % (len(files), len(out)))
    for c in out:
        print()
        print("[%s] %d crash%s  %s" % (c["id"], c["count"], "" if c["count"] == 1 else "es", c["exception"]))
        print("  apps:    %s" % ", ".join("%s (%d)" % kv for kv in sorted(c["apps"].items(), key=lambda kv: -kv[1])))
        print("  first:   %s" % c["firstSeen"])
        print("  last:    %s" % c["lastSeen"])
        for i, fr in enumerate(c["frames"]):
            print("  %-2d %s" % (i, fr))
        print("  example: %s" % c["example"])


if __name__ == "__main__":
    main()
