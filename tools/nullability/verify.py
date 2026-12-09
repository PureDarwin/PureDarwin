#!/usr/bin/env python3
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# verify.py docs.map OUT: fetches each page's Swift declaration from developer.apple.com's documentation data and records whether it shows an Optional
import sys, json, urllib.request, urllib.parse, re
rows = []
for l in open(sys.argv[1]):
    l = l.split("#")[0].strip()
    if l: rows.append(l.split())
out = open(sys.argv[2], "w")
for r in rows:
    cls, sel, what, path = r[0], r[1], r[2], r[3]
    url = "https://developer.apple.com/tutorials/data/documentation/"+__import__("os").environ.get("FW","foundation")+"/" + urllib.parse.quote(path, safe="/()_:") + ".json"
    page = "https://developer.apple.com/documentation/"+__import__("os").environ.get("FW","foundation")+"/" + path
    decl = None
    try:
        d = json.load(urllib.request.urlopen(url, timeout=30))
        for sec in d.get("primaryContentSections", []):
            for dd in sec.get("declarations", []):
                if "swift" in dd.get("languages", []):
                    decl = "".join(t.get("text", "") for t in dd["tokens"]); break
    except Exception as e:
        decl = None
    ok = "FETCH-FAILED"
    if decl is not None:
        if what == "return":
            ok = "optional" if (re.search(r"\?\(", decl) or re.search(r"\)\s*->\s*[^\n]*\?\s*$", decl) or re.search(r":\s*[^\n,=(]*\?\s*(\{|$)", decl) or "init?" in decl or decl.rstrip().endswith("?") or re.search(r"\?\s*\{\s*get", decl) or re.search(r"->\s*\(?[^\n]*\)?\?\s*$", decl)) else "NOT-OPTIONAL"
        else:
            kw = what.split(":", 1)[1]
            ok = "optional" if re.search(r"\b\w+\s*:\s*[\w.\[\]<>]+\?", decl) else "NOT-OPTIONAL"
    out.write("%s\t%s\t%s\t%s\t%s\t%s\n" % (ok, cls, sel, what, page, (decl or "").replace("\n", " ")))
    print(ok, cls, sel, what)
