#!/usr/bin/env python3
# pdsymbolicate.py - adds symbols and file:line from local binaries and dSYMs to .ips crash reports
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import argparse
import bisect
import glob
import json
import os
import struct
import sys

MH_MAGIC_64 = 0xFEEDFACF
FAT_MAGIC = 0xCAFEBABE
LC_SEGMENT_64 = 0x19
LC_SYMTAB = 0x2
LC_UUID = 0x1B


def load_report(path):
    with open(path) as f:
        text = f.read()
    # the header line, then the body
    nl = text.find("\n")
    try:
        header = json.loads(text[:nl])
        body = json.loads(text[nl + 1:])
    except ValueError:
        header, body = None, json.loads(text)
    return header, body


def save_report(header, body, out):
    if header is not None:
        out.write(json.dumps(header, separators=(",", ":")) + "\n")
    out.write(json.dumps(body, indent=1) + "\n")


class MachO:
    """One Mach-O slice, its UUID, segments, symbols and DWARF line table."""

    def __init__(self, data, off):
        self.data, self.base = data, off
        if struct.unpack_from("<I", data, off)[0] != MH_MAGIC_64:
            raise ValueError("not a 64-bit Mach-O")
        ncmds = struct.unpack_from("<I", data, off + 16)[0]
        self.uuid, self.text_vmaddr, self.sections = None, 0, {}
        self.symoff = self.nsyms = self.stroff = self.strsize = 0
        p = off + 32
        for _ in range(ncmds):
            cmd, size = struct.unpack_from("<II", data, p)
            if cmd == LC_SEGMENT_64:
                seg = data[p + 8:p + 24].rstrip(b"\0").decode()
                vmaddr = struct.unpack_from("<Q", data, p + 24)[0]
                nsect = struct.unpack_from("<I", data, p + 64)[0]
                if seg == "__TEXT":
                    self.text_vmaddr = vmaddr
                for s in range(nsect):
                    sp = p + 72 + s * 80
                    sname = data[sp:sp + 16].rstrip(b"\0").decode()
                    addr, ssize, soff = struct.unpack_from("<QQI", data, sp + 32)
                    self.sections[(seg, sname)] = (addr, ssize, soff)
            elif cmd == LC_SYMTAB:
                self.symoff, self.nsyms, self.stroff, self.strsize = struct.unpack_from("<IIII", data, p + 8)
            elif cmd == LC_UUID:
                self.uuid = data[p + 8:p + 24].hex().upper()
            p += size
        self._syms, self._lines = None, None

    def section(self, seg, name):
        s = self.sections.get((seg, name))
        if not s or not s[2]:
            return b""
        return self.data[self.base + s[2]:self.base + s[2] + s[1]]

    def symbols(self):
        if self._syms is None:
            syms = []
            for i in range(self.nsyms):
                strx, ntype, _, _, value = struct.unpack_from("<IBBhQ", self.data, self.base + self.symoff + i * 16)
                if ntype & 0xE0 or (ntype & 0x0E) != 0x0E:
                    continue
                s = self.base + self.stroff + strx
                name = self.data[s:self.data.index(b"\0", s)].decode("utf-8", "replace")
                syms.append((value, name[1:] if name.startswith("_") else name))
            syms.sort()
            self._syms = ([a for a, _ in syms], [n for _, n in syms])
        return self._syms

    def symbol_at(self, addr):
        addrs, names = self.symbols()
        i = bisect.bisect_right(addrs, addr) - 1
        if i < 0:
            return None, 0
        return names[i], addr - addrs[i]

    def line_at(self, addr):
        if self._lines is None:
            self._lines = sorted(parse_debug_line(self))
            self._starts = [r[0] for r in self._lines]
        i = bisect.bisect_right(self._starts, addr) - 1
        if i < 0:
            return None
        _, f, line, end = self._lines[i]
        return (f, line) if addr < end else None


def macho_slices(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 32:
        return []
    if struct.unpack_from(">I", data, 0)[0] == FAT_MAGIC:
        out = []
        for i in range(struct.unpack_from(">I", data, 4)[0]):
            off = struct.unpack_from(">I", data, 8 + i * 20 + 8)[0]
            try:
                out.append(MachO(data, off))
            except ValueError:
                pass
        return out
    try:
        return [MachO(data, 0)]
    except ValueError:
        return []


# --- DWARF .debug_line, versions 2 to 5 ---

def uleb(b, p):
    v = s = 0
    while True:
        x = b[p]
        p += 1
        v |= (x & 0x7F) << s
        s += 7
        if not x & 0x80:
            return v, p


def sleb(b, p):
    v = s = 0
    while True:
        x = b[p]
        p += 1
        v |= (x & 0x7F) << s
        s += 7
        if not x & 0x80:
            if x & 0x40:
                v -= 1 << s
            return v, p


def cstr(b, p):
    e = b.index(b"\0", p)
    return b[p:e].decode("utf-8", "replace"), e + 1


def read_form(b, p, form, off64, strs, line_strs):
    if form == 0x08:
        return cstr(b, p)
    if form in (0x0E, 0x1F):
        o = struct.unpack_from("<Q" if off64 else "<I", b, p)[0]
        tbl = strs if form == 0x0E else line_strs
        return (cstr(tbl, o)[0] if o < len(tbl) else "?"), p + (8 if off64 else 4)
    if form == 0x0F:
        return uleb(b, p)
    if form == 0x0B:
        return b[p], p + 1
    if form == 0x05:
        return struct.unpack_from("<H", b, p)[0], p + 2
    if form == 0x06:
        return struct.unpack_from("<I", b, p)[0], p + 4
    if form == 0x07:
        return struct.unpack_from("<Q", b, p)[0], p + 8
    if form == 0x1E:
        return b[p:p + 16], p + 16
    if form == 0x09:
        n, p = uleb(b, p)
        return b[p:p + n], p + n
    raise ValueError("form 0x%x" % form)


def parse_debug_line(mo):
    b = mo.section("__DWARF", "__debug_line")
    strs = mo.section("__DWARF", "__debug_str")
    line_strs = mo.section("__DWARF", "__debug_line_str")
    rows, p = [], 0
    while p + 4 <= len(b):
        unit_len = struct.unpack_from("<I", b, p)[0]
        off64 = unit_len == 0xFFFFFFFF
        if off64:
            unit_len = struct.unpack_from("<Q", b, p + 4)[0]
            p += 12
        else:
            p += 4
        end = p + unit_len
        try:
            rows.extend(parse_line_unit(b, p, end, off64, strs, line_strs))
        except (ValueError, IndexError, struct.error):
            pass
        p = end
    return rows


def parse_line_unit(b, p, end, off64, strs, line_strs):
    ver = struct.unpack_from("<H", b, p)[0]
    p += 2
    if ver >= 5:
        p += 2
    hlen = struct.unpack_from("<Q" if off64 else "<I", b, p)[0]
    p += 8 if off64 else 4
    prog = p + hlen
    min_inst = b[p]
    p += 2 if ver >= 4 else 1
    p += 1
    line_base = struct.unpack_from("<b", b, p)[0]
    line_range, opcode_base = b[p + 1], b[p + 2]
    p += 3
    std_lens = list(b[p:p + opcode_base - 1])
    p += opcode_base - 1

    if ver >= 5:
        tables = []
        for _ in range(2):
            nfmt = b[p]
            p += 1
            fmt = []
            for _ in range(nfmt):
                c, p = uleb(b, p)
                f, p = uleb(b, p)
                fmt.append((c, f))
            n, p = uleb(b, p)
            ents = []
            for _ in range(n):
                ent = {}
                for c, f in fmt:
                    ent[c], p = read_form(b, p, f, off64, strs, line_strs)
                ents.append(ent)
            tables.append(ents)
        dirs, files = tables
        names = []
        for f in files:
            di = f.get(2, 0)
            d = dirs[di].get(1, "") if di < len(dirs) else ""
            n = f.get(1, "?")
            names.append(n if n.startswith("/") or not d else d + "/" + n)
    else:
        dirs = [""]
        while b[p]:
            d, p = cstr(b, p)
            dirs.append(d)
        p += 1
        names = [""]
        while b[p]:
            n, p = cstr(b, p)
            di, p = uleb(b, p)
            _, p = uleb(b, p)
            _, p = uleb(b, p)
            d = dirs[di] if di < len(dirs) else ""
            names.append(n if n.startswith("/") or not d else d + "/" + n)
        p += 1

    out, seq = [], []
    p = prog
    addr, file, line = 0, 1, 1
    while p < end:
        op = b[p]
        p += 1
        if op >= opcode_base:
            adj = op - opcode_base
            addr += (adj // line_range) * min_inst
            line += line_base + adj % line_range
            seq.append((addr, file, line))
        elif op == 0:
            n, p = uleb(b, p)
            sub = b[p]
            if sub == 1:
                # each row runs to the next row's address
                for i, (a, f, ln) in enumerate(seq):
                    nxt = seq[i + 1][0] if i + 1 < len(seq) else addr
                    if nxt > a:
                        out.append((a, names[f] if f < len(names) else "?", ln, nxt))
                seq = []
                addr, file, line = 0, 1, 1
            elif sub == 2:
                addr = struct.unpack_from("<Q", b, p + 1)[0]
            p += n
        elif op == 1:
            seq.append((addr, file, line))
        elif op == 2:
            v, p = uleb(b, p)
            addr += v * min_inst
        elif op == 3:
            v, p = sleb(b, p)
            line += v
        elif op == 4:
            file, p = uleb(b, p)
        elif op == 8:
            addr += ((255 - opcode_base) // line_range) * min_inst
        elif op == 9:
            addr += struct.unpack_from("<H", b, p)[0]
            p += 2
        else:
            for _ in range(std_lens[op - 1]):
                _, p = uleb(b, p)
    return out


class Finder:
    """Finds the binary and the dSYM of each image, matched by UUID."""

    def __init__(self, sysroots, dsym_paths):
        self.sysroots, self.cache, self.dsyms = sysroots, {}, {}
        for d in dsym_paths:
            if os.path.isfile(d):
                self._index(d)
            for f in glob.glob(os.path.join(d, "**", "Contents", "Resources", "DWARF", "*"), recursive=True):
                self._index(f)

    def _index(self, path):
        try:
            for mo in macho_slices(path):
                if mo.uuid:
                    self.dsyms[mo.uuid] = mo
        except (OSError, ValueError, struct.error):
            pass

    def _open(self, path, uuid):
        try:
            for mo in macho_slices(path):
                if not uuid or mo.uuid == uuid:
                    return mo
        except (OSError, ValueError, struct.error):
            pass
        return None

    def get(self, img):
        key = (img.get("path"), img.get("uuid"))
        if key not in self.cache:
            uuid, path = (img.get("uuid") or "").replace("-", "").upper() or None, img.get("path", "")
            binary = dsym = None
            for root in self.sysroots:
                cand = os.path.join(root, path.lstrip("/")) if root else path
                if not binary and os.path.isfile(cand):
                    binary = self._open(cand, uuid)
                for f in glob.glob(cand + ".dSYM/Contents/Resources/DWARF/*"):
                    dsym = dsym or self._open(f, uuid)
            dsym = self.dsyms.get(uuid) or dsym
            if not dsym and binary and binary.section("__DWARF", "__debug_line"):
                dsym = binary
            self.cache[key] = (binary, dsym)
        return self.cache[key]


def symbolicate_frames(frames, images, finder, stats):
    for i, fr in enumerate(frames):
        idx = fr.get("imageIndex", -1)
        if idx is None or not 0 <= idx < len(images) or "imageOffset" not in fr:
            continue
        binary, dsym = finder.get(images[idx])
        # a return address points past its call, look up the call
        off = fr["imageOffset"] - (1 if i > 0 else 0)
        if "symbol" not in fr:
            for mo in (binary, dsym):
                if mo:
                    name, delta = mo.symbol_at(mo.text_vmaddr + off)
                    if name:
                        fr["symbol"], fr["symbolLocation"] = name, delta + fr["imageOffset"] - off
                        stats["symbols"] += 1
                        break
        if dsym:
            hit = dsym.line_at(dsym.text_vmaddr + off)
            if hit:
                fr["sourceFile"], fr["sourceLine"], fr["sourcePath"] = os.path.basename(hit[0]), hit[1], hit[0]
                stats["lines"] += 1


def symbolicate(body, finder):
    images = body.get("usedImages", [])
    stats = {"symbols": 0, "lines": 0}
    lists = [t.get("frames", []) for t in body.get("threads", [])]
    if "lastExceptionBacktrace" in body:
        lists.append(body["lastExceptionBacktrace"])
    for frames in lists:
        symbolicate_frames(frames, images, finder, stats)
    return stats


def render_text(body, out):
    images = body.get("usedImages", [])
    ex = body.get("exception", {})
    w = out.write
    w("Process:   %s [%s]\n" % (body.get("procName"), body.get("pid")))
    w("Path:      %s\n" % body.get("procPath"))
    w("OS:        %s %s\n" % (body.get("osVersion", {}).get("train", ""), body.get("osVersion", {}).get("build", "")))
    w("Date:      %s\n\n" % body.get("captureTime"))
    w("Exception: %s%s\n" % (ex.get("type"), " (%s)" % ex["signal"] if ex.get("signal") else ""))
    w("Codes:     %s\n" % ex.get("codes"))
    for img, msgs in body.get("asi", {}).items():
        for k, v in msgs.items():
            w("%s %s: %s\n" % (img, k, v.rstrip()))
    w("\n")

    def frames(fl):
        for i, fr in enumerate(fl):
            idx = fr.get("imageIndex", -1)
            name = images[idx]["name"] if 0 <= idx < len(images) else "???"
            sym = fr.get("symbol")
            where = "%s + %d" % (sym, fr.get("symbolLocation", 0)) if sym else "0x%x" % fr.get("pc", 0)
            src = " (%s:%d)" % (fr["sourceFile"], fr["sourceLine"]) if "sourceFile" in fr else ""
            w("%-3d %-28s 0x%016x %s%s\n" % (i, name, fr.get("pc", 0), where, src))

    if "lastExceptionBacktrace" in body:
        w("Last Exception Backtrace:\n")
        frames(body["lastExceptionBacktrace"])
        w("\n")
    for n, t in enumerate(body.get("threads", [])):
        w("Thread %d%s%s:\n" % (n, " Crashed" if t.get("triggered") else "", " :: " + t["name"] if t.get("name") else ""))
        frames(t.get("frames", []))
        w("\n")
    w("Binary Images:\n")
    for img in images:
        w("0x%x - 0x%x %s <%s> %s\n" % (img["base"], img["base"] + img.get("size", 1) - 1, img.get("name"),
                                       img.get("uuid", ""), img.get("path")))


def main():
    ap = argparse.ArgumentParser(description="Symbolicate a PureDarwin .ips crash report")
    ap.add_argument("report")
    ap.add_argument("-s", "--sysroot", action="append", default=[],
                    help="directory the report's image paths live under, repeatable, / by default")
    ap.add_argument("-d", "--dsym", action="append", default=[], help="dSYM bundle, directory of dSYMs, or DWARF file")
    ap.add_argument("-o", "--output", help="write here instead of stdout")
    ap.add_argument("-i", "--in-place", action="store_true", help="rewrite the report")
    ap.add_argument("-t", "--text", action="store_true", help="a readable crash log instead of JSON")
    a = ap.parse_args()

    header, body = load_report(a.report)
    stats = symbolicate(body, Finder(a.sysroot or [""], a.dsym))
    dest = a.report if a.in_place else a.output
    out = open(dest, "w") if dest else sys.stdout
    if a.text:
        render_text(body, out)
    else:
        save_report(header, body, out)
    sys.stderr.write("pdsymbolicate: %d symbols, %d source lines added\n" % (stats["symbols"], stats["lines"]))


if __name__ == "__main__":
    main()
