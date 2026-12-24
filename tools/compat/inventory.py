# inventory.py - classify every SDK framework and /usr/lib library by how much of it PureDarwin provides
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# inventory.py --sdk SDKROOT --root SYSTEMTREE [--src TREE] [--json OUT] > framework-inventory.md
# Reads only the SDK's .tbd text stubs, never its headers.
import argparse, json, os, re, subprocess, sys

TINY = 16  # bytes, a function this small does no real work (return 0/nil, empty body)
PARTIAL = 25.0  # percent, real code that covers less than this is only a start
TOOLS = {"nm": "llvm-nm", "objdump": "llvm-objdump"}


def tbd_docs(path):
    """Yield (install_name, symbols, reexported) for each document of a tbd v4 stub, x86_64 only."""
    text = open(path, errors="replace").read()
    for doc in re.split(r"^--- !tapi-tbd.*$", text, flags=re.M)[1:]:
        m = re.search(r"^install-name:\s*'?([^'\n]+)'?", doc, re.M)
        if not m:
            continue
        syms, reexp = set(), []
        # each "- targets: [...]" item under exports/reexports, with its key lists
        for sect in re.finditer(r"^(exports|reexports|reexported-libraries):\s*\n((?:[ ]+.*\n?)*)", doc, re.M):
            for item in re.split(r"^\s*- targets:", sect.group(2), flags=re.M)[1:]:
                tg = item[: item.index("]")]
                if "x86_64-macos" not in tg:
                    continue
                for key, body in re.findall(r"([a-z-]+):\s*\[([^\]]*)\]", item[item.index("]") + 1:]):
                    names = [n.strip().strip("'\"") for n in body.split(",") if n.strip()]
                    if key == "libraries":
                        reexp += names
                    elif key in ("symbols", "weak-symbols", "thread-local-symbols"):
                        syms.update(n for n in names if not n.startswith("$ld$"))
                    elif key == "objc-classes":
                        for n in names:
                            syms.update({"_OBJC_CLASS_$_" + n, "_OBJC_METACLASS_$_" + n})
                    elif key == "objc-eh-types":
                        syms.update("_OBJC_EHTYPE_$_" + n for n in names)
                    elif key == "objc-ivars":
                        syms.update("_OBJC_IVAR_$_" + n for n in names)
        yield m.group(1), syms, reexp


def run(*a):
    return subprocess.run(a, capture_output=True, text=True).stdout


def resolve(root, inst):
    p = root + inst
    if os.path.exists(p):
        return p
    # a framework installed flat, without Versions/A
    p2 = re.sub(r"/Versions/[A-Z]/", "/", p)
    return p2 if os.path.exists(p2) else None


def reexports(path):
    out, on = [], False
    for line in run(TOOLS["objdump"], "--macho", "--private-headers", path).splitlines():
        if "LC_REEXPORT_DYLIB" in line:
            on = True
        elif on and line.strip().startswith("name "):
            out.append(line.split()[1])
            on = False
    return out


def own_exports(path):
    return {l.split()[-1] for l in run(TOOLS["nm"], "-gU", "--defined-only", "--arch=x86_64", path).splitlines() if l.strip()}


def all_exports(root, path, seen=None):
    seen = seen if seen is not None else set()
    if path in seen:
        return set()
    seen.add(path)
    s = own_exports(path)
    for r in reexports(path):
        p = resolve(root, r)
        if p:
            s |= all_exports(root, p, seen)
    return s


def tiny_ratio(path):
    """Share of text symbols (exported and local, ObjC methods included) no larger than TINY bytes."""
    rows = []
    for l in run(TOOLS["nm"], "-n", "--defined-only", "--arch=x86_64", path).splitlines():
        p = l.split(None, 2)
        if len(p) == 3 and p[1] in "tT":
            rows.append(int(p[0], 16))
    if len(rows) < 2:
        return None, len(rows)
    sizes = [b - a for a, b in zip(rows, rows[1:]) if b > a]
    return sum(1 for s in sizes if s <= TINY) / len(sizes), len(rows)


def find_source(src, name):
    if not src:
        return ""
    base = name.replace(".framework", "").split(".")[0]
    short = base[3:] if base.startswith("lib") else base
    for d in ("src/Frameworks", "src/Libraries", "src/Userspace", "src/ThirdParty"):
        for n in (base, short, short.lower()):
            if os.path.isdir(os.path.join(src, d, n)):
                return f"{d}/{n}"
    # the nix package named after it, else the first one that installs it
    for n in (base, short):
        f = os.path.join(src, "nix/pkgs/apple", n.lower() + ".nix")
        if os.path.isfile(f):
            return os.path.relpath(f, src)
    pat = re.compile(re.escape(base) + (r"\.framework" if name.endswith(".framework") else r"[.0-9A-Z]*\.dylib"))
    for sub in ("nix/pkgs/apple", "nix/pkgs/base", "nix/pkgs"):
        for dp, _, fs in os.walk(os.path.join(src, sub)):
            for f in sorted(fs):
                if f.endswith(".nix") and pat.search(open(os.path.join(dp, f), errors="replace").read()):
                    return os.path.relpath(os.path.join(dp, f), src)
    return ""


def entries(sdk):
    fw = os.path.join(sdk, "System/Library/Frameworks")
    for n in sorted(os.listdir(fw)):
        t = os.path.join(fw, n, n[:-10] + ".tbd")
        if n.endswith(".framework") and os.path.isfile(t):
            yield n, t
    lib = os.path.join(sdk, "usr/lib")
    # versioned names are symlinks to one stub, the shortest name stands for it
    by = {}
    for n in os.listdir(lib):
        t = os.path.join(lib, n)
        if n.endswith(".tbd") and os.path.isfile(t):
            r = os.path.realpath(t)
            if r not in by or len(n) < len(by[r]):
                by[r] = n
    for r, n in sorted(by.items(), key=lambda x: x[1].lower()):
        yield n[:-4], r


def own_code(root, path, sdk_names, seen=None):
    """The binary plus the re-exported libraries that are not SDK libraries of their own (Foundation over libFoundation)."""
    seen = seen if seen is not None else set()
    if path in seen:
        return []
    seen.add(path)
    out = [path]
    for r in reexports(path):
        p = resolve(root, r)
        if p and r not in sdk_names:
            out += own_code(root, p, sdk_names, seen)
    return out


def classify(sdk, root, src):
    rows = []
    ents = list(entries(sdk))
    sdk_names = set()
    for _, tbd in ents:
        sdk_names |= {d[0] for d in tbd_docs(tbd)}
    for name, tbd in ents:
        docs = list(tbd_docs(tbd))
        if not docs:
            continue
        inst, want, _ = docs[0]
        # an umbrella's stub carries its re-exported children as further documents
        for _, s, _ in docs[1:]:
            want |= s
        path = resolve(root, inst)
        row = {"name": name, "install_name": inst, "sdk_symbols": len(want), "source": find_source(src, name)}
        if not path:
            row.update(status="missing", exported=0, pct=0.0)
            rows.append(row)
            continue
        have = all_exports(root, path)
        code = own_code(root, path, sdk_names)
        own = set().union(*(own_exports(p) for p in code))
        hit = len(want & have)
        tiny, ntext = tiny_ratio(max(code, key=os.path.getsize))
        rex = [r for r in reexports(path) if r in sdk_names]
        if rex and len(own & want) * 4 < max(hit, 1):
            status = "forwarded"
        elif tiny is not None and tiny >= 0.6:
            status = "shimmed"
        elif ntext < 3 and not rex:
            status = "shimmed"
        else:
            status = "implemented"
        pct = round(100.0 * hit / len(want), 1) if want else 0.0
        # an umbrella such as Cocoa has only its version symbols, a share of those says nothing
        if status == "implemented" and pct < PARTIAL and len(want) > 2:
            status = "partial"
        row.update(status=status, exported=hit, pct=pct,
                   tiny=round(tiny, 2) if tiny is not None else None, reexports=rex)
        rows.append(row)
    return rows


def markdown(rows):
    out = ["# Framework inventory", "",
           "Every framework and /usr/lib library in the macOS 26 SDK, against what PureDarwin builds. "
           "Generated by tools/compat/inventory.py from the SDK's .tbd stubs and a built system tree.", "",
           "- implemented: real code for at least a quarter of the exports",
           "- partial: real code, for less than a quarter of the exports",
           "- shimmed: present, but most functions are tiny stubs (60% or more of text symbols are 16 bytes or less)",
           "- forwarded: most of what it exports comes from a re-exported library",
           "- missing: not built", "",
           "Coverage is the share of the stub's x86_64 exports that the built binary exports, re-exports followed.", ""]
    counts = {}
    for r in rows:
        k = ("framework" if r["name"].endswith(".framework") else "library", r["status"])
        counts[k] = counts.get(k, 0) + 1
    out += ["| | implemented | partial | shimmed | forwarded | missing |", "|---|---|---|---|---|---|"]
    for kind in ("framework", "library"):
        out.append(f"| {kind} | " + " | ".join(str(counts.get((kind, s), 0)) for s in ("implemented", "partial", "shimmed", "forwarded", "missing")) + " |")
    out += ["", "| Name | Status | Coverage | Exported / SDK | Source |", "|---|---|---|---|---|"]
    order = {"implemented": 0, "partial": 1, "shimmed": 2, "forwarded": 3, "missing": 4}
    for r in sorted(rows, key=lambda r: (not r["name"].endswith(".framework"), order[r["status"]], r["name"].lower())):
        out.append(f"| {r['name']} | {r['status']} | {r['pct']}% | {r['exported']} / {r['sdk_symbols']} | {r['source']} |")
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdk", required=True)
    ap.add_argument("--root", required=True, help="built system tree")
    ap.add_argument("--src", default="", help="PureDarwin checkout, for source paths")
    ap.add_argument("--json")
    ap.add_argument("--bin", default="", help="directory with llvm-nm and llvm-objdump")
    a = ap.parse_args()
    if a.bin:
        for k in TOOLS:
            TOOLS[k] = os.path.join(a.bin, TOOLS[k])
    rows = classify(a.sdk, a.root.rstrip("/"), a.src)
    if a.json:
        json.dump(rows, open(a.json, "w"), indent=1)
    sys.stdout.write(markdown(rows))


if __name__ == "__main__":
    main()
