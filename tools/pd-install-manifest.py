#!/usr/bin/env python3
# pd-install-manifest.py - what an image installs, so an updater can tell system files from a person's data
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   pd-install-manifest.py --root STAGING [--esp esp.img] --release 2026.12 --version 26.5 --build 25F74 --commit REV
#
# Writes into the staged root, which is what the image is then made from:
#   /var/db/pd-install/<release>.manifest      the root filesystem
#   /var/db/pd-install/<release>.esp.manifest  the EFI system partition, when --esp is given (read with mtools)
#   /var/db/pd-install/current                 a link to the first
#
# Root manifest, one entry a line, sorted by path, tab-separated:
#   type (f, d, l)  mode (octal)  uid  gid  size  sha256  path  [link target]
# size is 0 and sha256 is "-" for all but files. Paths are absolute, as on the installed system. The two
# manifests are not listed. ESP manifest:
#   f  flag  size  sha256  path
# flag is "mutable" for a file an install rewrites (boot-args.txt carries the root's UUID), "-" otherwise.
# A FAT volume keeps no owner or mode. A path with a tab or newline in it stops the build: there is none in
# a system tree, and no escaping means no second way to read a line.
# Run it under fakeroot after the image's chown, so the owners are the installed ones. Nothing here depends
# on the time or on the size of the image.
import argparse, hashlib, os, stat, subprocess, sys

FORMAT = 1
MUTABLE_ESP = {"boot-args.txt", "bootargs.txt"}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def check(path):
    if "\t" in path or "\n" in path:
        sys.exit("pd-install-manifest: tab or newline in path %r" % path)
    return path


def header(a, what):
    return ("# pd-install-manifest %d: %s\n# release %s\n# macos-version %s\n# macos-build %s\n# commit %s\n"
            % (FORMAT, what, a.release, a.version, a.build, a.commit))


def root_lines(root, skip):
    out = []
    for d, dirs, files in os.walk(root):
        for name in dirs + files:
            p = os.path.join(d, name)
            rel = check("/" + os.path.relpath(p, root))
            if rel in skip:
                continue
            st = os.lstat(p)
            ids = "%04o\t%d\t%d" % (stat.S_IMODE(st.st_mode), st.st_uid, st.st_gid)
            if stat.S_ISLNK(st.st_mode):
                out.append((rel, "l\t%s\t0\t-\t%s\t%s" % (ids, rel, check(os.readlink(p)))))
            elif stat.S_ISDIR(st.st_mode):
                out.append((rel, "d\t%s\t0\t-\t%s" % (ids, rel)))
            elif stat.S_ISREG(st.st_mode):
                out.append((rel, "f\t%s\t%d\t%s\t%s" % (ids, st.st_size, sha256(p), rel)))
            else:
                sys.exit("pd-install-manifest: %s is not a file, directory or link" % rel)
    return [l for _, l in sorted(out)]


def esp_lines(img):
    names = subprocess.run(["mdir", "-/", "-b", "-i", img, "::"], check=True, capture_output=True, text=True).stdout
    out = []
    for n in sorted(l for l in names.splitlines() if l.startswith("::/") and not l.endswith("/")):
        data = subprocess.run(["mtype", "-i", img, n], check=True, capture_output=True).stdout
        path = check(n[2:])
        flag = "mutable" if os.path.basename(path).lower() in MUTABLE_ESP else "-"
        out.append("f\t%s\t%d\t%s\t%s" % (flag, len(data), hashlib.sha256(data).hexdigest(), path))
    return out


def write(path, text):
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, 0o644)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--esp")
    for k in ("release", "version", "build", "commit"):
        ap.add_argument("--" + k, required=True)
    a = ap.parse_args()
    # /var is a link to private/var in the tree, the entries carry the real path
    var = "private/var" if os.path.isdir(os.path.join(a.root, "private", "var")) else "var"
    rel = "/" + var + "/db/pd-install"
    where = a.root + rel
    os.makedirs(where, mode=0o755, exist_ok=True)
    main_name, esp_name = a.release + ".manifest", a.release + ".esp.manifest"
    link = os.path.join(where, "current")
    if os.path.lexists(link):
        os.unlink(link)
    os.symlink(main_name, link)
    if a.esp and os.path.exists(a.esp):
        write(os.path.join(where, esp_name), header(a, "esp") + "".join(l + "\n" for l in esp_lines(a.esp)))
    skip = {rel + "/" + main_name, rel + "/" + esp_name}
    write(os.path.join(where, main_name), header(a, "root") + "".join(l + "\n" for l in root_lines(a.root, skip)))


main()
