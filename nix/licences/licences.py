# licences.py - writes an image's licence tree, or the source bundle of its GPL and LGPL components
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   licences.py tree <components.json> <out/usr/share/licenses>
#   licences.py sources <copyleft.json> <out>

import json, os, re, shutil, sys, tarfile, zipfile

LICENCE_FILE = re.compile(r"^(copying|copyright|licen[cs]e|notice|unlicense|patents|exceptions)([._-].*)?$", re.I)
SPDX_LINE = re.compile(rb"SPDX-License-Identifier:\s*([A-Za-z0-9.+() -]+?)\s*(?:\*/|-->|$)", re.M)
SPDX_TOKEN = re.compile(r"[A-Za-z0-9.+-]+")
# licence files kept at any depth in a PureDarwin source tree, where each component directory
# carries the licence of the code it took from upstream
DEEP_LICENCE_FILE = re.compile(r"^(copying|copyright|licen[cs]e|apple_license)(\.(txt|md))?$", re.I)
MAX_FILE = 1 << 20
MAX_FILES = 40
MAX_TREE_FILES = 200

MIRRORS = {
    "gnu": "https://ftpmirror.gnu.org/",
    "gnome": "https://download.gnome.org/",
    "savannah": "https://download.savannah.gnu.org/releases/",
    "sourceforge": "https://downloads.sourceforge.net/",
    "xorg": "https://www.x.org/releases/",
    "gnupg": "https://gnupg.org/ftp/gcrypt/",
    "openbsd": "https://cdn.openbsd.org/pub/OpenBSD/",
    "kernel": "https://cdn.kernel.org/pub/",
}


def url(u):
    m = re.match(r"mirror://([^/]+)/(.*)", u)
    return MIRRORS[m.group(1)] + m.group(2) if m and m.group(1) in MIRRORS else u


def wanted(rel):
    # licence files at the top of the source and one directory down (LICENSES/, llvm/LICENSE.TXT)
    parts = rel.split("/")
    if len(parts) > 2:
        return False
    return bool(LICENCE_FILE.match(parts[-1])) or (len(parts) == 2 and parts[0].upper() in ("LICENSES", "LICENCES"))


def strip_top(names):
    tops = {n.split("/", 1)[0] for n in names}
    return len(tops) == 1 and all("/" in n for n in names if n not in tops)


_cache = {}


def licence_files(src):
    """[(relative name, bytes)] of the licence files in a source archive or directory."""
    if src in _cache:
        return _cache[src]
    found = []
    try:
        if os.path.isdir(src):
            for root, dirs, files in os.walk(src):
                for f in sorted(files):
                    rel = os.path.relpath(os.path.join(root, f), src)
                    p = os.path.join(root, f)
                    if (wanted(rel) or DEEP_LICENCE_FILE.match(f)) and os.path.isfile(p) and os.path.getsize(p) <= MAX_FILE:
                        found.append((rel, open(p, "rb").read()))
        elif zipfile.is_zipfile(src):
            with zipfile.ZipFile(src) as z:
                names = [i.filename for i in z.infolist() if not i.is_dir()]
                strip = strip_top(names)
                for i in z.infolist():
                    rel = i.filename.split("/", 1)[1] if strip and "/" in i.filename else i.filename
                    if not i.is_dir() and wanted(rel) and i.file_size <= MAX_FILE:
                        found.append((rel, z.read(i)))
        elif tarfile.is_tarfile(src):
            with tarfile.open(src) as t:
                members = [m for m in t.getmembers() if m.isfile()]
                strip = strip_top([m.name.lstrip("./") for m in members])
                for m in members:
                    n = m.name.lstrip("./")
                    rel = n.split("/", 1)[1] if strip and "/" in n else n
                    if wanted(rel) and m.size <= MAX_FILE:
                        found.append((rel, t.extractfile(m).read()))
    except (OSError, tarfile.TarError, zipfile.BadZipFile, EOFError) as e:
        print(f"warning: licences: cannot read {src}: {e}", file=sys.stderr)
    found.sort()
    _cache[src] = found[:MAX_TREE_FILES if os.path.isdir(src) else MAX_FILES]
    return _cache[src]


def spdx_headers(src):
    """the SPDX-License-Identifier expressions in a source directory from the PureDarwin tree"""
    exprs = set()
    if not os.path.isdir(src):
        return exprs
    for root, _, files in os.walk(src):
        for f in files:
            try:
                with open(os.path.join(root, f), "rb") as fh:
                    head = fh.read(4096)
            except OSError:
                continue
            for m in SPDX_LINE.finditer(head):
                e = m.group(1).decode(errors="replace").strip()
                if SPDX_TOKEN.fullmatch(e.split()[0].strip("()")):
                    exprs.add(e)
    return exprs


def spdx_ids(expr):
    return [t for t in SPDX_TOKEN.findall(expr) if t not in ("AND", "OR", "WITH")]


def licence_line(l):
    return f"{l['spdx']} ({l['name']})" if l["spdx"] else l["name"]


def tree(components_json, out):
    components = json.load(open(components_json))
    spdx_dir = os.environ["spdx"]
    os.makedirs(out, exist_ok=True)
    used = set()
    rows, copyleft = [], []
    for c in components:
        d = os.path.join(out, c["name"])
        os.makedirs(d, exist_ok=True)
        texts = []
        if c["src"]:
            for rel, data in licence_files(c["src"]):
                name = rel.replace("/", "_")
                with open(os.path.join(d, name), "wb") as f:
                    f.write(data)
                texts.append(name)
        for extra in c.get("extraSrcs", []):
            prefix = extra["name"] + "_"
            for rel, data in licence_files(extra["src"]):
                name = prefix + rel.replace("/", "_")
                if name in texts:
                    name = f"{len(texts)}_{name}"
                with open(os.path.join(d, name), "wb") as f:
                    f.write(data)
                texts.append(name)
        headers = sorted(spdx_headers(c["src"])) if c["tree"] and c["src"] else []
        licences = [licence_line(l) for l in c["licences"]]
        for l in c["licences"]:
            if l["spdx"]:
                used.add(l["spdx"])
        for e in headers:
            used.update(spdx_ids(e))
        lines = [f"Name: {c['name']}", f"Version: {c['version'] or 'unversioned'}"]
        lines += [f"Licence: {l}" for l in licences]
        lines += [f"SPDX header: {e}" for e in headers]
        if c["homepage"]:
            lines.append(f"Homepage: {c['homepage']}")
        lines += [f"Source: {url(u)}" for u in c["urls"]]
        if c["srcName"] and c["srcHash"]:
            lines.append(f"Source file: {c['srcName']} ({c['srcHash']})")
        if c["tree"]:
            lines.append("Source: the PureDarwin source tree of this release")
        if c["inputs"]:
            lines.append("Made from: " + ", ".join(c["inputs"]))
        if c["patches"]:
            lines.append(f"Patches: {len(c['patches'])}, published with the release sources")
        if texts:
            lines.append("Licence files: " + ", ".join(texts))
        with open(os.path.join(d, "PACKAGE"), "w") as f:
            f.write("\n".join(lines) + "\n")
        if not licences and not headers and not texts:
            print(f"warning: licences: no licence data or licence text for {c['name']} {c['version']}", file=sys.stderr)
        shown = headers if headers else [l["spdx"] or l["name"] for l in c["licences"]]
        rows.append((c["name"], c["version"], "; ".join(shown) if headers else ", ".join(shown or texts or ["see the files"])))
        if c["copyleft"]:
            copyleft.append(c)

    # PureDarwin's own: the APSL its system comes under and the project's licence
    pd = os.path.join(out, "PureDarwin")
    os.makedirs(pd, exist_ok=True)
    shutil.copy(os.environ["apsl"], os.path.join(pd, "APSL-2.0.txt"))
    shutil.copy(os.environ["pdLicence"], os.path.join(pd, "PUREDARWIN_LICENSE.txt"))
    shutil.copy(os.environ["drmDmaBufLicence"], os.path.join(pd, "BSD-2-Clause-Matt-Macy.txt"))
    used.update(["APSL-2.0", "MPL-2.0", "BSD-2-Clause"])

    common = os.path.join(out, "common")
    os.makedirs(common, exist_ok=True)
    for i in sorted(used):
        p = os.path.join(spdx_dir, i + ".txt")
        if os.path.exists(p):
            shutil.copy(p, os.path.join(common, i + ".txt"))

    # long names (a firmware set named for its chips) get a line of their own
    w, v = 30, 18
    with open(os.path.join(out, "NOTICE"), "w") as f:
        f.write(
            "PureDarwin\n\n"
            "PureDarwin is free software. Its kernel and core system come from open source releases under the\n"
            "APSL-2.0, with BSD and MIT code throughout. PureDarwin's own code has no single licence, each\n"
            "file's SPDX header says which applies: new PureDarwin code is mostly MPL-2.0 OR BSD-2-Clause,\n"
            "Vali's own frameworks are as their headers say (Foundation is MPL-2.0, with a few older files\n"
            "under MPL-2.0 OR BSD-2-Clause), and historical PureDarwin code keeps its original licences.\n"
            "The table below lists the licences found in each component's headers. The texts are in\n"
            "PureDarwin/ and common/.\n\n"
            "The fbsdkpi dma-buf sync-file ioctls include code from FreeBSD drm-kmod,\n"
            "Copyright (c) 2016 Matt Macy (mmacy@nextbsd.org), under BSD-2-Clause.\n"
            "See PureDarwin/BSD-2-Clause-Matt-Macy.txt.\n\n"
            "The system also carries the components below, each under its own licence. Every component has a\n"
            "directory of the same name here with its PACKAGE description (version, licence, where the source\n"
            "comes from) and the licence files its source ships. The full texts of the licences named here\n"
            "are in common/, under their SPDX identifiers.\n\n"
            "For the GPL and LGPL components, see SOURCE for how to get their complete source code.\n\n"
            "PureDarwin comes as is, without warranty of any kind, to the extent the licences allow.\n\n")
        f.write(f"{'Component'.ljust(w)}{'Version'.ljust(v)}Licence\n")
        for n, ver, lic in rows:
            if len(n) >= w:
                f.write(n + "\n")
                n = ""
            f.write(f"{n.ljust(w)}{(ver or '-')[:v - 2].ljust(v)}{lic}\n")

    with open(os.path.join(out, "SOURCE"), "w") as f:
        tarball = f"puredarwin-{os.environ['version']}-sources.tar.zst"
        f.write(
            "Source code for the GPL and LGPL components\n\n"
            "The components below are under the GNU General Public License or the GNU Lesser General Public\n"
            "License. The complete source for these components is published with each release as\n"
            f"{tarball}. It holds the exact archives this system was built from, the patches\n"
            "applied to them and the scripts that build them.\n\n"
            "The source of PureDarwin's own components is the PureDarwin source tree at the release's tag.\n\n")
        for c in copyleft:
            lic = ", ".join(l["spdx"] or l["name"] for l in c["licences"])
            f.write(f"{c['name']} {c['version']}  ({lic})\n")
            for u in c["urls"]:
                f.write(f"    {url(u)}\n")
            if c["srcName"] and c["srcHash"]:
                f.write(f"    {c['srcName']}  {c['srcHash']}\n")
            if c["patches"]:
                f.write(f"    {len(c['patches'])} patches\n")


README = """PureDarwin sources

The complete corresponding source of every GPL and LGPL component in a PureDarwin release:
under sources/, per component, the exact source archive the images were built from, the
patches applied to it in the order they are applied, and SOURCE.txt with its version, licence
and upstream URL. puredarwin-build-scripts.tar.gz is the flake that builds them (flake.nix,
flake.lock, image.nix and nix/), the package definitions say how each one is configured and built.

How it is published

  Every release publishes this as puredarwin-<version>-sources.tar.zst next to its images.
  It is built from the release tag by

    nix build .#hydraJobs.sources-tarball

  which joins the sources of all release images. Hydra's release job and the release workflow
  (.github/workflows/release.yml) fail when it does not build, so no release goes out without it.
  The sources of one image alone come from nix build .#image-<name>.sources.

The source of PureDarwin's own components is the PureDarwin source tree at the release's tag.
"""


def store_name(p):
    # /nix/store/<hash>-name -> name, a file inside a store path keeps its own name
    return os.path.basename(p)[33:] if os.path.dirname(p) == "/nix/store" else os.path.basename(p)


def sources(copyleft_json, out):
    comps = json.load(open(copyleft_json))
    os.makedirs(out, exist_ok=True)
    seen = set()
    for c in comps:
        d = os.path.join(out, "sources", f"{c['name']}-{c['version']}" if c["version"] else c["name"])
        os.makedirs(d, exist_ok=True)
        info = [f"Name: {c['name']}", f"Version: {c['version']}"]
        info += ["Licence: " + licence_line(l) for l in c["licences"]]
        info += [f"Source: {url(u)}" for u in c["urls"]]
        if c["src"]:
            base = c["srcName"] or store_name(c["src"])
            if os.path.isdir(c["src"]):
                # a checkout is packed as it is, links and all
                base += ".tar.gz"
                with tarfile.open(os.path.join(d, base), "w:gz") as t:
                    t.add(c["src"], arcname=base[:-7], filter=lambda i: (setattr(i, "mtime", 1), i)[1])
            else:
                os.symlink(c["src"], os.path.join(d, base))
            if c["srcHash"]:
                info.append(f"Source file: {base} ({c['srcHash']})")
            seen.add(c["src"])
        elif c["inputs"]:
            info.append("Made from: " + ", ".join(c["inputs"]) + " (their sources are in this bundle)")
        if c["patches"]:
            os.makedirs(os.path.join(d, "patches"), exist_ok=True)
            for i, p in enumerate(c["patches"]):
                # copied, a patch inside a larger store path (nixpkgs) is only a file of it
                shutil.copyfile(p, os.path.join(d, "patches", f"{i:03d}-{store_name(p)}"))
            info.append(f"Patches: {len(c['patches'])}, in patches/ in the order they are applied")
        with open(os.path.join(d, "SOURCE.txt"), "w") as f:
            f.write("\n".join(info) + "\n")
    with open(os.path.join(out, "README"), "w") as f:
        f.write(README)


if __name__ == "__main__":
    {"tree": tree, "sources": sources}[sys.argv[1]](sys.argv[2], sys.argv[3])
