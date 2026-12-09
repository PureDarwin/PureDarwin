# strip-tbd-target.py TARGET FILE... : drop one target from tbd v4 files, in place
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# A target list that names TARGET shrinks by that entry. A list entry (exports:,
# reexported-libraries:, ...) whose list names only TARGET is dropped with its body.
import re
import sys

target = sys.argv[1]
flow = re.compile(r"^(\s*)((?:- )?)targets:\s*\[(.*)\]\s*$")


def rewrite(path):
    out = []
    skip_indent = None
    with open(path) as f:
        for line in f.read().split("\n"):
            if skip_indent is not None:
                if line.strip() == "" or len(line) - len(line.lstrip()) > skip_indent:
                    continue
                skip_indent = None
            m = flow.match(line)
            if m:
                names = [n.strip() for n in m.group(3).split(",") if n.strip()]
                kept = [n for n in names if n != target]
                if kept != names:
                    if kept:
                        line = "%s%stargets: [ %s ]" % (m.group(1), m.group(2), ", ".join(kept))
                    elif m.group(2):
                        skip_indent = len(m.group(1))
                        continue
                    else:
                        sys.exit("%s: top-level targets names only %s" % (path, target))
            out.append(line)
    with open(path, "w") as f:
        f.write("\n".join(out))


for p in sys.argv[2:]:
    rewrite(p)
