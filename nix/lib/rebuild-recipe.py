# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# rebuild-recipe.py - turns recorded build commands into compile_commands.json, link.json and a dev bundle for pd-rebuild
#   record RECORD_DIR BUILD_DIR OUT   collect the recorder's files
#   bundle RECORDED OUT ROOT NAME PREPARE [RELINK_DIR...]   move the commands to the image's paths
import json, os, re, shlex, shutil, sys

DEPS = "/usr/local/pd-dev/deps"
STORE = re.compile(r"/nix/store/[a-z0-9]{32}-[^/\s:,'\"=]+(?:/[^\s:,'\"=]*)?")


def record(rec_dir, build_dir, out):
    recs = [json.load(open(os.path.join(rec_dir, f))) for f in os.listdir(rec_dir) if f.endswith(".json")]
    recs.sort(key=lambda r: r["t"])
    compiles, links = [], []
    for r in recs:
        a = r["arguments"]
        if "-c" in a:
            src = next(x for x in reversed(a) if re.search(r"\.(m|mm|c|cc|cpp|cxx|s|S)$", x))
            compiles.append({"directory": r["directory"], "arguments": a, "file": src, "output": a[a.index("-o") + 1]})
        else:
            links.append({"directory": r["directory"], "arguments": a, "output": a[a.index("-o") + 1]})
    if not links:
        sys.exit("rebuild-recipe: no link command was recorded")
    json.dump(compiles, open(os.path.join(out, "compile_commands.json"), "w"), indent=1)
    json.dump({"build_dir": build_dir, "links": links}, open(os.path.join(out, "link.json"), "w"), indent=1)


class Mover:
    def __init__(self, out, root, build_dir):
        self.out, self.root, self.build_dir = out, root, build_dir
        self.deps = set()

    def path(self, p):
        if p.startswith(self.build_dir):
            return self.root + "/src" + p[len(self.build_dir):]
        m = re.match(r"(/nix/store/[^/]+)(/.*)?$", p)
        if not m:
            return p
        top, rest = m.group(1), m.group(2) or ""
        # packages installed in the image are used from there, headers and libraries alike
        if re.match(r"/(usr|System|Library)/", rest + "/"):
            return rest
        if rest.startswith("/bin/"):
            return "/usr/bin/" + os.path.basename(rest)
        # anything else rides along in the bundle, in the deps every bundle shares
        first = rest.split("/")[1] if rest else ""
        src = top + ("/" + first if first else "")
        dst = self.out + DEPS + "/" + os.path.basename(top) + ("/" + first if first else "")
        if src not in self.deps:
            self.deps.add(src)
            if not os.path.exists(dst):
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                if os.path.isdir(src):
                    shutil.copytree(src, dst, symlinks=True)
                else:
                    shutil.copy(src, dst)
                os.system("chmod -R u+w '%s'" % dst)
        return DEPS + "/" + os.path.basename(top) + rest

    def text(self, s):
        s = s.replace(self.build_dir, self.root + "/src")
        return STORE.sub(lambda m: self.path(m.group(0)), s)

    def args(self, a, link=False):
        out, skip = ["/usr/bin/clang"], False
        for i, x in enumerate(a[1:], 1):
            if skip:
                skip = False
                continue
            # the build's sysroot is PureDarwin's own SDK, the image installs the same headers
            if x == "-isysroot":
                skip = True
                continue
            # an include dir the build named but that does not exist added nothing
            if x.startswith("-I") and x[2:].startswith("/nix/store/") and not os.path.exists(x[2:]):
                continue
            if x.startswith("-fuse-ld="):
                out.append("-fuse-ld=/usr/bin/ld")
                continue
            out.append(self.text(x))
        # many store lib dirs fold into /usr/lib, which would then shadow a shipped one (a static libz behind the
        # image's libz.dylib), so shipped dirs are searched first
        if link:
            shipped = [x for x in out if x.startswith("-L" + DEPS)]
            out = out[:1] + shipped + [x for x in out[1:] if x not in shipped]
        return out


def relink(tree, d):
    """Copies of sources in d become links to the source, so an edit reaches them."""
    by_name = {}
    for dp, ds, fs in os.walk(tree):
        if (dp + "/").startswith(os.path.join(tree, d) + "/"):
            continue
        ds.sort()
        for f in sorted(fs):
            by_name.setdefault(f, []).append(os.path.join(dp, f))
    full = os.path.join(tree, d)
    for f in sorted(os.listdir(full)):
        p = os.path.join(full, f)
        if os.path.islink(p):
            continue
        data = open(p, "rb").read()
        for cand in by_name.get(f, []):
            if not os.path.islink(cand) and open(cand, "rb").read() == data:
                os.remove(p)
                os.symlink(os.path.relpath(cand, full), p)
                break


def bundle(recorded, out, root, name, prepare, relink_dirs):
    link = json.load(open(os.path.join(recorded, "recipe/link.json")))
    compiles = json.load(open(os.path.join(recorded, "recipe/compile_commands.json")))
    mv = Mover(out, root, link["build_dir"])
    base = out + root
    shutil.copytree(os.path.join(recorded, "tree"), base + "/src", symlinks=True)
    os.system("chmod -R u+w '%s'" % base)
    for dp, ds, fs in os.walk(base + "/src"):
        for f in ds + fs:
            p = os.path.join(dp, f)
            if os.path.islink(p) and os.readlink(p).startswith("/nix/store/"):
                t = mv.path(os.readlink(p))
                os.remove(p)
                os.symlink(t, p)
    for d in relink_dirs:
        relink(base + "/src", d)

    ccmds, lines = [], []
    for c in compiles:
        a = mv.args(c["arguments"])
        d = mv.text(c["directory"])
        ccmds.append({"directory": d, "arguments": a, "file": mv.text(c["file"]), "output": mv.text(c["output"])})
        lines.append("cc1 %s %s %s" % (shlex.quote(mv.text(c["output"])), shlex.quote(mv.text(c["file"])), " ".join(map(shlex.quote, a))))
    links = []
    for l in link["links"]:
        links.append(" ".join(map(shlex.quote, mv.args(l["arguments"], link=True))))
    install = None
    for l in link["links"]:
        for x in l["arguments"]:
            if x.startswith("-Wl,-install_name,"):
                install = (x.split(",", 2)[2], l["output"])
    if not install:
        sys.exit("rebuild-recipe: the link has no -install_name")

    json.dump(ccmds, open(base + "/compile_commands.json", "w"), indent=1)
    with open(base + "/build.sh", "w") as f:
        f.write("# generated from the nix recipe of %s, run by pd-rebuild\n" % name)
        f.write("cd %s/src\n" % root)
        f.write("\n".join(lines) + "\ncc_wait || exit 1\n")
        f.write("\n".join(links) + "\n")
    with open(base + "/prepare.sh", "w") as f:
        f.write("cd %s/src\n%s\n" % (root, prepare))
    with open(base + "/install", "w") as f:
        f.write("%s\n%s/src/%s\n" % (install[0], root, install[1]))
    # on the default PATH, which has no /usr/local/bin
    os.makedirs(out + "/usr/bin", exist_ok=True)
    shutil.copy(os.environ["PD_REBUILD_SCRIPT"], out + "/usr/bin/pd-rebuild")
    os.chmod(out + "/usr/bin/pd-rebuild", 0o755)
    left = sorted({m for x in open(base + "/build.sh").read().split() for m in STORE.findall(x)})
    if left:
        sys.exit("rebuild-recipe: store paths left in build.sh: %s" % left)


if sys.argv[1] == "record":
    record(*sys.argv[2:5])
else:
    bundle(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], sys.argv[6], sys.argv[7:])
