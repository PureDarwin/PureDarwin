# build.py - writes a framework stub package: the headers, a tbd in place of each library, the same paths as the package
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# usage: build.py LAYOUT LISTS ARCH OUT NAME=DIR...
# LAYOUT and LISTS/ARCH/*.exports are made by lists.py. NAME=DIR are the trees that the layout's headers come from.
import os, shutil, sys


def tbd(path, arch):
    meta, reexported, names = {}, [], {"": [], "weak": [], "tlv": [], "reexport": []}
    for line in open(path).read().splitlines():
        if line.startswith("# reexport-library: "):
            reexported.append(line.split(": ", 1)[1])
        elif line.startswith("#"):
            key, _, value = line[2:].partition(": ")
            meta[key] = value
        elif line:
            kind, _, name = line.rpartition(" ")
            names[kind].append(name)
    target = "[ %s-macos ]" % arch
    seq = lambda items: "[ " + ", ".join("'%s'" % i for i in sorted(items)) + " ]"
    out = ["--- !tapi-tbd", "tbd-version: 4", "targets: " + target, "flags: [ not_app_extension_safe ]",
           "install-name: '%s'" % meta["install-name"], "current-version: " + meta["current-version"],
           "compatibility-version: " + meta["compatibility-version"]]
    if reexported:
        out += ["reexported-libraries:", "  - targets: " + target, "    libraries: " + seq(reexported)]
    if names[""] or names["weak"] or names["tlv"]:
        out += ["exports:", "  - targets: " + target]
        for kind, key in (("", "symbols"), ("weak", "weak-symbols"), ("tlv", "thread-local-symbols")):
            if names[kind]:
                out.append("    %s: %s" % (key, seq(names[kind])))
    if names["reexport"]:
        out += ["reexports:", "  - targets: " + target, "    symbols: " + seq(names["reexport"])]
    return "\n".join(out + ["..."]) + "\n"


def main(layout, lists, arch, out, *trees):
    trees = dict(t.split("=", 1) for t in trees)
    for line in open(layout).read().splitlines():
        if not line or line.startswith("#"):
            continue
        kind, path, value = line.split("\t")
        dest = os.path.join(out, path)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        if kind == "header":
            tree, _, rel = value.partition(":")
            shutil.copyfile(os.path.join(trees[tree], rel), dest)
        elif kind == "link":
            os.symlink(value, dest)
        elif kind == "lib":
            with open(dest, "w") as f:
                f.write(tbd(os.path.join(lists, arch, value + ".exports"), arch))
        else:
            sys.exit("build.py: bad layout line: " + line)


main(*sys.argv[1:])
