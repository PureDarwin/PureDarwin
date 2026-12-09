#!/usr/bin/env python3
# pd_libsystem_split.py - sort libSystem's archives into the /usr/lib/system component dylibs
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# usage: pd_libsystem_split.py CONFIG OUTDIR CC LD NM ARCH
#
# CONFIG lists components in priority order:
#   component NAME
#   archive PATH     every member goes in
#   extra PATH       an archive of PD glue, ranked after every other archive
#   drop MEMBER      leave this archive member out
#   provider PATH    an archive or dylib the components may also bind to,
#                    no component exports a name a provider dylib exports
#   owner PATH       an archive of a library outside the split (libdyld), its
#                    exported names are its own as a provider dylib's are, and
#                    the components export what it calls
#   undefined NAME   a name left for dyld to find at runtime
#   public PATH      a list of names libSystem exports, one per line
#
# A name may be exported once in all of libSystem, by the first component that
# has it, as the old single libSystem link did by archive order. A later member
# that defines it again is left out when it adds nothing else, otherwise the
# name is made local to it. A member that needs a name nothing provides is left
# out too, as the old link never pulled it. A component exports the public
# names it defines and what the other components call, the rest stays local
# so it cannot shadow another library's name in a flat lookup. Writes
# OUTDIR/NAME.list and OUTDIR/NAME.exports.

import os
import shutil
import subprocess
import sys

CPU = {"x86_64": 0x01000007, "arm64": 0x0100000c, "arm": 12, "riscv64": 24}


def thin(data, arch):
    # a fat archive (compiler-rt ships one): take this arch's slice
    if data[:4] != b"\xca\xfe\xba\xbe":
        return data
    n = int.from_bytes(data[4:8], "big")
    for i in range(n):
        e = data[8 + 20 * i:28 + 20 * i]
        cpu, off, size = (int.from_bytes(e[k:k + 4], "big") for k in (0, 8, 12))
        if cpu == CPU.get(arch):
            return data[off:off + size]
    sys.exit(f"no {arch} slice")


def members(path, arch):
    with open(path, "rb") as f:
        data = thin(f.read(), arch)
    if data[:8] != b"!<arch>\n":
        sys.exit(f"{path}: not an ar archive")
    off = 8
    longnames = b""
    while off + 60 <= len(data):
        hdr = data[off:off + 60]
        name = hdr[:16].decode().rstrip()
        size = int(hdr[48:58].decode().strip())
        body = data[off + 60:off + 60 + size]
        off += 60 + size + (size & 1)
        if name.startswith("#1/"):
            n = int(name[3:])
            name = body[:n].split(b"\0", 1)[0].decode()
            body = body[n:]
        elif name == "//":
            longnames = body
            continue
        elif name.startswith("/") and name[1:].isdigit():
            start = int(name[1:])
            name = longnames[start:longnames.index(b"\n", start)].decode().rstrip("/")
        elif name.endswith("/") and name != "/":
            name = name[:-1]
        if name in ("/", "/SYM64/") or name.startswith("__.SYMDEF"):
            continue
        yield name, body


def symbols(nm, paths):
    # (all strong globals, the exported ones, every definition) per object,
    # weak definitions may repeat
    out = {p: (set(), set(), set()) for p in paths}
    for i in range(0, len(paths), 500):
        r = subprocess.run([nm, "-A", "-m", "--defined-only", *paths[i:i + 500]],
                           capture_output=True, text=True, check=True)
        for line in r.stdout.splitlines():
            path, _, rest = line.partition(": ")
            if path not in out:
                continue
            name = rest.split()[-1]
            if "non-external" in rest:
                continue
            out[path][2].add(name)
            if " weak " in rest or "(absolute)" in rest:
                continue
            out[path][0].add(name)
            if "private external" not in rest:
                out[path][1].add(name)
    return out


def undefined(nm, paths):
    out = {p: set() for p in paths}
    for i in range(0, len(paths), 500):
        r = subprocess.run([nm, "-A", "-u", *paths[i:i + 500]],
                           capture_output=True, text=True, check=True)
        for line in r.stdout.splitlines():
            path, _, rest = line.partition(": ")
            if path in out and rest.split():
                out[path].add(rest.split()[-1])
    return out


def provided(nm, path):
    r = subprocess.run([nm, "-g", "--defined-only", "-j", path],
                       capture_output=True, text=True, check=True)
    return {l.strip() for l in r.stdout.splitlines() if l.strip() and not l.endswith(":")}


def archive_exports(nm, path):
    # the names an archive's members define with default visibility
    r = subprocess.run([nm, "-m", "--defined-only", path], capture_output=True, text=True, check=True)
    out = set()
    for line in r.stdout.splitlines():
        if " external " in line and "private external" not in line and "non-external" not in line:
            out.add(line.split()[-1])
    return out


def archive_undefined(nm, path):
    # the names an archive's members call that it does not define itself
    r = subprocess.run([nm, "-u", path], capture_output=True, text=True, check=True)
    return {l.split()[-1] for l in r.stdout.splitlines() if l.strip() and not l.endswith(":")}


def main():
    config, outdir, cc, ld, nm, arch = sys.argv[1:]
    comps = []
    extern = {"___dso_handle"}
    # what a provider dylib (libdyld) exports is its own, components keep their copy local
    taken = set()
    # what an owner calls, the components export it as they do for each other
    outside = set()
    public = set()
    for line in open(config):
        kind, _, arg = line.strip().partition(" ")
        if kind == "component":
            comps.append({"name": arg, "archives": [], "extras": [], "drop": set()})
        elif kind in ("archive", "extra"):
            comps[-1][kind + "s"].append(arg)
        elif kind == "drop":
            comps[-1]["drop"].add(arg)
        elif kind == "provider":
            names = provided(nm, arg)
            extern |= names
            if arg.endswith(".dylib"):
                taken |= names
        elif kind == "owner":
            names = archive_exports(nm, arg)
            extern |= names
            taken |= names
            outside |= archive_undefined(nm, arg)
        elif kind == "undefined":
            extern.add(arg)
        elif kind == "public":
            for l in open(arg):
                w = l.split()
                if w and not w[0].startswith("#"):
                    public.add(w[0])

    shutil.rmtree(outdir, ignore_errors=True)
    os.makedirs(outdir)
    order = []
    for c in comps:
        d = os.path.join(outdir, c["name"])
        os.makedirs(d)
        objs = []
        for a, archive in enumerate(c["archives"]):
            for m, (name, body) in enumerate(members(archive, arch)):
                if name in c["drop"]:
                    continue
                p = os.path.join(d, f"{a:02d}_{m:05d}_{name}")
                with open(p, "wb") as f:
                    f.write(body)
                objs.append(p)
        c["objs"] = objs
        order += [(c, p) for p in objs]
    # the glue objects rank below every archive
    for c in comps:
        c["glue"] = []
        for a, e in enumerate(c["extras"]):
            for m, (name, body) in enumerate(members(e, arch)):
                p = os.path.join(outdir, c["name"], f"zz{a:02d}_{m:05d}_{name}")
                with open(p, "wb") as f:
                    f.write(body)
                c["glue"].append(p)
        order += [(c, p) for p in c["glue"]]

    syms = symbols(nm, [p for _, p in order])
    undef = undefined(nm, [p for _, p in order])
    # A member needing what nothing defines: the old link only had it when
    # dead stripping removed those calls. Leave it out when no other member
    # uses it, otherwise give its component a trap in place of each name.
    have = set(extern)
    wanted = set()
    for _, p in order:
        have |= syms[p][2]
        wanted |= undef[p]
    traps = {}
    live = []
    for c, p in order:
        # the assembler leaves unused unprefixed names undefined, ld ignores them
        missing = {s for s in undef[p] if s.startswith("_") and s not in have}
        if missing and not (syms[p][2] & wanted):
            print(f"{c['name']}: {os.path.basename(p)} left out, needs "
                  f"{' '.join(sorted(missing))[:200]}", file=sys.stderr)
            continue
        if missing:
            print(f"{c['name']}: {os.path.basename(p)} gets traps for "
                  f"{' '.join(sorted(missing))[:200]}", file=sys.stderr)
            traps.setdefault(c["name"], set()).update(missing)
        live.append((c, p))
    order = live
    for c in comps:
        if c["name"] not in traps:
            continue
        src = os.path.join(outdir, c["name"], "zz_traps.c")
        with open(src, "w") as f:
            for i, s in enumerate(sorted(traps[c["name"]])):
                f.write(f'__attribute__((visibility("hidden"), noreturn)) void pd_trap_{i}(void) '
                        f'__asm__("{s}");\nvoid pd_trap_{i}(void) {{ __builtin_trap(); }}\n')
        obj = src[:-2] + ".o"
        subprocess.run([cc, "-arch", arch, "-c", "-O1", "-ffreestanding", src, "-o", obj],
                       check=True)
        syms.update(symbols(nm, [obj]))
        order.append((c, obj))

    exported = {}
    needed = {}
    for c in comps:
        c["seen"] = set()
        c["kept"] = []
    for c, p in order:
        allg, exp, _ = syms[p]
        dups = (allg & c["seen"]) | {s for s in exp if exported.get(s, c) is not c}
        if dups and dups >= allg:
            continue
        if dups:
            unexp = p + ".unexp"
            with open(unexp, "w") as f:
                f.write("".join(s + "\n" for s in sorted(dups)))
            local = p + ".local.o"
            subprocess.run([cc, "-arch", arch, "-r", "-nostdlib", f"-fuse-ld={ld}",
                            f"-Wl,-unexported_symbols_list,{unexp}", p, "-o", local],
                           check=True)
            print(f"{c['name']}: {os.path.basename(p)} keeps its own "
                  f"{' '.join(sorted(dups))}", file=sys.stderr)
            undef[local] = undef[p]
            p = local
            allg = allg - dups
            exp = exp - dups
        for s in undef.get(p, ()):
            needed.setdefault(s, set()).add(c["name"])
        c["seen"] |= allg
        for s in exp:
            exported.setdefault(s, c)
        c["kept"].append(p)

    for c in comps:
        with open(os.path.join(outdir, c["name"] + ".list"), "w") as f:
            f.write("".join(p + "\n" for p in c["kept"]))
        names = sorted(s for s, o in exported.items()
                       if o is c and s not in taken and (not public or s in outside or s in public
                                      or needed.get(s, set()) - {c["name"]}))
        with open(os.path.join(outdir, c["name"] + ".exports"), "w") as f:
            f.write("".join(s + "\n" for s in names))


main()
