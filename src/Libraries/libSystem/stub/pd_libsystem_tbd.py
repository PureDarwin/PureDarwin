#!/usr/bin/env python3
# pd_libsystem_tbd.py - a flat link-time stub for the libSystem umbrella
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# usage: pd_libsystem_tbd.py NM TARGET OUT DYLIB...
#
# ld resolves the umbrella's re-exports by their /usr/lib/system install names,
# which only exist in the target's root. Linking against this stub instead binds
# every name to libSystem.B.dylib itself, and dyld finds it through the
# re-exports at run time. -lSystem picks a .tbd over the .dylib beside it.

import subprocess
import sys


def main():
    nm, target, out, *dylibs = sys.argv[1:]
    strong, weak, tlv = set(), set(), set()
    for d in dylibs:
        r = subprocess.run([nm, "-m", "-g", "--defined-only", d],
                           capture_output=True, text=True, check=True)
        for line in r.stdout.splitlines():
            if not line.strip() or "(absolute)" in line or "private external" in line:
                continue
            name = line.split()[-1]
            if "__thread_vars" in line:
                tlv.add(name)
            elif " weak " in line:
                weak.add(name)
            else:
                strong.add(name)
    weak -= strong

    def block(key, names):
        if not names:
            return ""
        quoted = ", ".join("'" + n + "'" for n in sorted(names))
        return f"    {key}: [ {quoted} ]\n"

    with open(out, "w") as f:
        f.write("--- !tapi-tbd\ntbd-version: 4\n"
                f"targets: [ {target} ]\n"
                "install-name: '/usr/lib/libSystem.B.dylib'\n"
                "current-version: 1292.100.5\ncompatibility-version: 1\n"
                f"exports:\n  - targets: [ {target} ]\n"
                + block("symbols", strong) + block("weak-symbols", weak)
                + block("thread-local-symbols", tlv) + "...\n")


main()
