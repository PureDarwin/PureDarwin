# link-stub-check.py - compare the SDK's link stubs against the symbols the built dylibs really export
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# usage: link-stub-check.py NM OTOOL STUB.tbd INSTALL_NAME DYLIB...
import re, subprocess, sys

nm, otool, tbd, install, *dylibs = sys.argv[1:]
text = open(tbd).read()
stub = set()
for body in re.findall(r"symbols:\s*\[(.*?)\]", text, re.S):
    stub |= {s.strip().strip("'") for s in body.replace("\n", " ").split(",") if s.strip()}
m = re.search(r"install-name:\s*'([^']+)'", text)
errors = []
if not m or m.group(1) != install:
    errors.append("install-name %s, wanted %s" % (m and m.group(1), install))

real = set()
for d in dylibs:
    out = subprocess.run([nm, "-gU", d], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        f = line.split()
        if len(f) == 3:
            real.add(f[2])
    if d == dylibs[0]:
        got = subprocess.run([otool, "-D", d], capture_output=True, text=True, check=True).stdout.split()[-1]
        if got != install:
            errors.append("%s has install name %s, wanted %s" % (d, got, install))

# the stub also lists the unsuffixed spelling of $INODE64-style names for arm64
extra_ok = {s.split("$")[0] for s in real if "$" in s}
missing_in_dylib = sorted(s for s in stub - real if s not in extra_ok)
missing_in_stub = sorted(real - stub)
if missing_in_dylib:
    errors.append("%d symbols in the stub the dylib does not export (a link succeeds, dyld fails): %s" % (len(missing_in_dylib), " ".join(missing_in_dylib[:40])))
if missing_in_stub:
    errors.append("%d symbols the dylib exports the stub lacks (a link against them fails): %s" % (len(missing_in_stub), " ".join(missing_in_stub[:40])))
print("%s: stub %d, dylib %d" % (tbd, len(stub), len(real)))
if errors:
    print("\n".join(errors))
    sys.exit(1)
