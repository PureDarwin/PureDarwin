#!/usr/bin/env python3
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# annotate.py DIR TABLE: wraps every header under DIR in NS_ASSUME_NONNULL and applies the `nullable` table.
# The table lines read: Class selector-prefix return | Class selector-prefix param:keyword ; Class may be * .
# Nullability follows the Swift signatures on developer.apple.com, an existing annotation in a header is kept.
import re, sys, os

def load(table):
    rows = []
    for l in open(table):
        l = l.split("#")[0].strip()
        if l: rows.append(l.split())
    return rows

def safe(text):
    # BEGIN and END at the same #if depth and no #include between them
    depth = 0; at = {}
    inside = False
    for l in text.split("\n"):
        t = l.strip()
        if re.match(r"#\s*(if|ifdef|ifndef)\b", t): depth += 1
        elif re.match(r"#\s*endif\b", t): depth -= 1
        if t == "NS_ASSUME_NONNULL_BEGIN": at.setdefault("b", []).append(depth); inside = True
        elif t == "NS_ASSUME_NONNULL_END": at.setdefault("e", []).append(depth); inside = False
        elif inside and re.match(r"#\s*(import|include)\b", t): return False
    return at.get("b") == at.get("e")

def wrap(src):
    if "NS_ASSUME_NONNULL_BEGIN" in src: return src, False
    lines = src.split("\n")
    first = next((i for i, l in enumerate(lines) if re.match(r"\s*(@interface|@protocol\s+\w+\s*(<|$)|typedef|enum|FOUNDATION_EXPORT|NS_INLINE|extern|struct|@class)", l) and not l.startswith("@class") ), None)
    # the last include or forward declaration before the first declaration
    start = 0
    for i, l in enumerate(lines):
        if re.match(r"\s*#\s*(import|include)\b", l) or re.match(r"\s*@class\b", l) or re.match(r"\s*#\s*(define|ifndef)\b", l): start = i + 1
        if first is not None and i >= first: break
    end = len(lines)
    for i in range(len(lines) - 1, -1, -1):
        if re.match(r"\s*#\s*endif\b", lines[i]): end = i; break
    if first is None: return src, False
    # END goes before the include guard's #endif when that closes the file, else at the end of the file
    after = "\n".join(lines[end + 1:]).strip() if end < len(lines) else ""
    if after and not after.startswith("//") and not after.startswith("/*"):
        end = len(lines)
    lines[end:end] = ["", "NS_ASSUME_NONNULL_END", ""]
    lines[start:start] = ["", "NS_ASSUME_NONNULL_BEGIN", ""]
    return "\n".join(lines), True

decl = re.compile(r"^([-+])\s*\(([^)]*(?:\([^)]*\))?[^)]*)\)\s*([^;{]*?)\s*(;|\{)", re.M | re.S)

def selector_parts(rest):
    # "foo:(T)a bar:(T)b" -> [("foo", "a"), ...]; "foo" -> [("foo", None)]
    parts = re.findall(r"(\w+)\s*:\s*(\([^)]*(?:\([^)]*\))?[^)]*\))?\s*(\w+)?", rest)
    if not parts: return [(rest.strip().split()[0], None, None)] if rest.strip() else []
    return parts

def annotate(src, rows):
    out = []; pos = 0; cls = "*"
    # track the class by scanning @interface lines
    spans = [(m.start(), m.group(1)) for m in re.finditer(r"@(?:interface|protocol)\s+(\w+)", src)]
    def cls_at(p):
        c = "*"
        for s, n in spans:
            if s <= p: c = n
        return c
    changed = False
    def rep(m):
        nonlocal changed
        kind, ret, rest = m.group(1), m.group(2), m.group(3)
        c = cls_at(m.start())
        parts = selector_parts(rest)
        sel = "".join(p[0] + ":" for p in parts) if parts and parts[0][1] is not None or ":" in rest else (parts[0][0] if parts else "")
        newret = ret; newrest = rest
        for r in rows:
            rc, prefix, what = r[0], r[1], r[2]
            if rc != "*" and rc != c: continue
            if not ((sel == prefix) if ':' not in prefix else sel.startswith(prefix)): continue
            if what == "return" and "nullable" not in ret and "_Nullable" not in ret and re.search(r"\*|\bid\b|instancetype|\^|\bClass\b|\bSEL\b", ret):
                newret = "nullable " + ret
            elif what.startswith("param:"):
                kw = what[6:]
                def pr(pm):
                    if pm.group(1) == kw and pm.group(2) and "nullable" not in pm.group(2) and "_Nullable" not in pm.group(2):
                        return pm.group(1) + ":(nullable " + pm.group(2)[1:-1] + ")" + (pm.group(3) or "")
                    return pm.group(0)
                newrest = re.sub(r"(\w+)\s*:\s*(\([^)]*(?:\([^)]*\))?[^)]*\))\s*(\w+)?", pr, newrest)
        if newret != ret or newrest != rest:
            changed = True
            return "%s (%s)%s%s" % (kind, newret, newrest, m.group(4))
        return m.group(0)
    return decl.sub(rep, src), changed

def inits(src):
    # an initialiser written without a return type is an instancetype one
    src = re.sub(r"^-\s+(init\w*)", r"- (instancetype)\1", src, flags=re.M)
    # a parameter written without a type is an id one
    def fix(m):
        t = m.group(0)
        i = t.find("NS_")
        head, tail = (t, "") if i < 0 else (t[:i], t[i:])
        return re.sub(r"(\w+):(?!\()(?=[A-Za-z_]\w*\s*(?:[;{]|\w+:|$))", r"\1:(id)", head) + tail
    return re.sub(r"^[-+][^;{\n]*[;{]", fix, src, flags=re.M)

prop = re.compile(r"^(\s*@property)\s*(\(([^)]*)\))?\s*([^;\n]*?)(\w+)\s*;", re.M)

def properties(src, rows):
    # @property declarations take nullable as an attribute
    spans = [(m.start(), m.group(1)) for m in re.finditer(r"@(?:interface|protocol)\s+(\w+)", src)]
    def cls_at(p):
        c = "*"
        for st, n in spans:
            if st <= p: c = n
        return c
    changed = False
    def rep(m):
        nonlocal changed
        name, attrs, typ = m.group(5), m.group(3) or "", m.group(4)
        if "nullable" in attrs or "_Nullable" in typ: return m.group(0)
        if not re.search(r"\*|\bid\b|\bClass\b|\^", typ): return m.group(0)
        c = cls_at(m.start())
        for r in rows:
            if r[2] == "return" and r[1] == name and r[0] in ("*", c):
                changed = True
                new = (attrs + ", nullable") if attrs else "nullable"
                return "%s(%s) %s%s;" % (m.group(1), new, typ, name)
        return m.group(0)
    return prop.sub(rep, src), changed

def throwing(src):
    # a method that reports through NSError ** returns a nullable object, which is what Swift turns into a throwing call
    def rep(m):
        kind, ret, rest, end = m.group(1), m.group(2), m.group(3), m.group(4)
        if re.search(r"NSError\s*\*\s*(?:_Nullable\s*)?\*", rest) and "nullable" not in ret and "_Nullable" not in ret \
           and re.search(r"\*|\bid\b|instancetype", ret):
            return "%s (nullable %s)%s%s" % (kind, ret, rest, end)
        return m.group(0)
    return decl.sub(rep, src)

def errors(src):
    # NSError ** parameters are nullable pointers to nullable errors
    n = re.sub(r"\(\s*NSError\s*\*\s*\*\s*\)", "(NSError * _Nullable * _Nullable)", src)
    return n

if __name__ == "__main__":
    root, table = sys.argv[1], sys.argv[2]
    rows = load(table)
    cw = ca = 0
    only = set(os.environ.get('ONLY', '').split(',')) - {''}
    for d, _, fs in os.walk(root):
        for f in fs:
            if not f.endswith(".h"): continue
            if only and f[:-2] not in only: continue
            p = os.path.join(d, f); s = open(p).read()
            s2, w = wrap(s)
            if w and not safe(s2):
                print('skipped', p); s2, w = s, False
            s2, a = annotate(s2, rows)
            s3 = errors(inits(s2)) if "NS_ASSUME_NONNULL_BEGIN" in s2 else errors(s2)
            if "NS_ASSUME_NONNULL_BEGIN" in s3: s3 = throwing(s3)
            s3, pc = properties(s3, rows)
            if s3 != s:
                open(p, "w").write(s3); cw += w; ca += a
    print("wrapped", cw, "annotated", ca)
