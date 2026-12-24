# site.py - the compatibility site: static HTML from a compatibility database and the framework inventory
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# site.py --db DIR --out DIR [--apps apps.json] [--inventory inventory.json] [--docs-url https://puredarwin.org/]
# Without --docs-url the header links to ../ and ../handbook/, for a site at puredarwin.org/compat/. With it the links
# are absolute, for a site hosted somewhere else, such as cdn.lab004.dev/compat/. OUT is replaced in one step, so a
# server can serve it while it's being regenerated.
# The output is meant for puredarwin.org/compat/, next to the mdBook docs, and copies the docs' colours.
# Screenshots and logs are copied into the output, never into the source tree.
import argparse, html, json, os, re, shutil, sys

import charts, compatdb

HERE = os.path.dirname(os.path.abspath(__file__))
GOOD, FAIR = {"ok", "works", "launches"}, {"no-window", "hang", "exited"}
BACKEND_NAMES = {"pd-vm": "PureDarwin VM", "pdlinux": "pdlinux", "brackish": "Brackish", "static": "static check"}
BUILD_NAMES = {"source": "built from source", "binary": "unmodified Mac binary"}

CSS = """
:root{--canvas:#f6f6f6;--surface:#fff;--border:#e3e3e3;--fg:#2f2f2f;--heading:#1b1b1b;--muted:#6f6f6f;--link:#0d6efd;
--good:#e3f4e6;--fair:#fbf1d9;--bad:#fbe3e3;--none:#eee;color-scheme:light dark}
@media (prefers-color-scheme:dark){:root{--canvas:#000;--surface:#121214;--border:#2a2a2e;--fg:#c7c7cc;--heading:#f2f2f4;
--muted:#8e8e93;--link:#6ea8fe;--good:#153a1f;--fair:#3d3215;--bad:#46181b;--none:#222}}
*{box-sizing:border-box}
body{margin:0;background:var(--canvas);color:var(--fg);font:15px/1.55 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif}
a{color:var(--link);text-decoration:none}a:hover{text-decoration:underline}
header{background:#000;color:#fff;border-bottom:1px solid rgba(255,255,255,.25)}
header .in,main{max-width:1152px;margin:0 auto;padding:0 20px}
header .in{display:flex;gap:24px;align-items:center;height:56px}
header a{color:rgba(255,255,255,.8)}header a.home{color:#fff;font-weight:600;font-size:17px;margin-right:auto}header a.on{color:#fff}
h1,h2,h3{color:var(--heading);line-height:1.25}h1{font-size:28px;margin:32px 0 8px}h2{font-size:20px;margin:32px 0 8px}
.lead{color:var(--muted);max-width:780px}
.card{background:var(--surface);border:1px solid var(--border);border-radius:6px;padding:16px;margin:16px 0}
table{border-collapse:collapse;width:100%;background:var(--surface);border:1px solid var(--border);font-size:14px}
th,td{text-align:left;padding:6px 10px;border-bottom:1px solid var(--border);vertical-align:top}
th{color:var(--muted);font-weight:600;white-space:nowrap}
td.num{text-align:right;font-variant-numeric:tabular-nums}
.st{display:inline-block;padding:1px 8px;border-radius:10px;font-size:13px;white-space:nowrap}
.good{background:var(--good)}.fair{background:var(--fair)}.bad{background:var(--bad)}.none{background:var(--none);color:var(--muted)}
.filters{display:flex;flex-wrap:wrap;gap:16px;margin:16px 0}
.filters label{color:var(--muted);font-size:14px}select,input{font:inherit;margin-left:6px;padding:2px 4px}
.shots{display:flex;flex-wrap:wrap;gap:16px}.shots figure{margin:0}.shots img{width:420px;max-width:100%;border:1px solid var(--border)}
figcaption{color:var(--muted);font-size:13px}
code{font-size:13px}.muted{color:var(--muted)}
details{margin:4px 0}summary{cursor:pointer}
footer{color:var(--muted);font-size:13px;margin:48px 0 32px}
"""

FILTER_JS = """
function pdFilter(){
  var f={};document.querySelectorAll('[data-filter]').forEach(function(s){f[s.dataset.filter]=s.value});
  document.querySelectorAll('tbody tr[data-row]').forEach(function(tr){
    var d=tr.dataset,show=true;
    if(f.toolkit&&d.toolkit!==f.toolkit)show=false;
    if(f.build&&d.build!==f.build)show=false;
    if(f.backend&&(' '+d.backends+' ').indexOf(' '+f.backend+' ')<0)show=false;
    if(f.status){var k=f.backend?d['st'+f.backend.replace('-','')]:d.statuses;if((' '+(k||'')+' ').indexOf(' '+f.status+' ')<0)show=false}
    if(f.q&&d.name.toLowerCase().indexOf(f.q.toLowerCase())<0)show=false;
    tr.style.display=show?'':'none'});
}
document.querySelectorAll('[data-filter]').forEach(function(s){s.addEventListener('input',pdFilter)});
"""


def e(x):
    return html.escape(str(x if x is not None else ""))


def cls(status):
    return "good" if status in GOOD else "fair" if status in FAIR else "none" if status in (None, "", "skipped") else "bad"


def badge(status):
    return f"<span class='st {cls(status)}'>{e(status or 'not tested')}</span>"


# the docs' address for the header links, None when the site sits next to the docs (puredarwin.org/compat/)
DOCS_URL = None


def page(title, body, nav, depth=0):
    up = "../" * depth
    docs = DOCS_URL or f"{up}../"
    links = [("index.html", "Apps", "apps"), ("history.html", "History", "history"), ("frameworks.html", "Frameworks", "frameworks"), ("about.html", "About", "about")]
    n = "".join(f"<a href='{up}{h}'{' class=on' if k == nav else ''}>{t}</a>" for h, t, k in links)
    return (f"<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
            f"<title>{e(title)} - PureDarwin compatibility</title><link rel=stylesheet href='{up}style.css'>"
            f"<header><div class=in><a class=home href='{docs}'>PureDarwin</a><a href='{docs}handbook/_Handbook.html'>Handbook</a>{n}</div></header>"
            f"<main>{body}<footer>Generated by tools/compat/site.py from the PureDarwin compatibility database. "
            f"Results are machine readable in <a href='{up}data/index.json'>data/index.json</a>.</footer></main></html>\n")


FRAMING = ("<p class=lead>PureDarwin aims at source compatibility with Darwin: software built from source for PureDarwin should "
           "build and run on it. Running unmodified Mac binaries is a side effect of that work, and pdlinux is the layer "
           "that runs them on a Linux host. Every result here says which way the app was tested, on a PureDarwin image "
           "in a virtual machine or on pdlinux, and whether it was built from source or is the Mac release as shipped.</p>")


def index_page(idx, results_by_file):
    apps = idx["apps"]
    toolkits = sorted({a["toolkit"] for a in apps if a["toolkit"]}, key=str.lower)
    seen = {b for a in apps for b in a["latest"]}
    present = [b for b in compatdb.BACKENDS if b in seen] + sorted(seen - set(compatdb.BACKENDS)) or compatdb.BACKENDS
    counts = {b: sum(1 for a in apps if a["latest"].get(b, {}).get("status") in GOOD) for b in present}
    tested = {b: sum(1 for a in apps if b in a["latest"]) for b in present}
    summary = ", ".join(f"{counts[b]} of {tested[b]} run or launch on {BACKEND_NAMES.get(b, b)}" for b in present)
    sel = lambda name, label, opts: (f"<label>{label}<select data-filter={name}><option value=''>all</option>"
                                     + "".join(f"<option value='{e(v)}'>{e(t)}</option>" for v, t in opts) + "</select></label>")
    body = ["<h1>App compatibility</h1>", FRAMING, f"<p>{len(apps)} apps, {summary}.</p>",
            "<div class=filters>",
            "<label>Search<input data-filter=q size=14></label>",
            sel("toolkit", "Toolkit", [(t, t) for t in toolkits]),
            sel("status", "Status", [(s, s) for s in idx["statuses"]]),
            sel("backend", "Tested on", [(b, BACKEND_NAMES.get(b, b)) for b in present]),
            sel("build", "Build", [(k, v) for k, v in BUILD_NAMES.items()]),
            "</div><table><thead><tr><th>App<th>Toolkit<th>Build"
            + "".join(f"<th>{BACKEND_NAMES.get(b, b)}" for b in present)
            + "<th>Missing symbols<th>Missing libraries<th>Version<th>Tested</tr></thead><tbody>"]
    for a in apps:
        lt = a["latest"]
        newest = max(lt.values(), key=lambda x: x["date"]) if lt else {}
        # the static numbers come from the newest result that has them
        st = next((lt[b] for b in present if b in lt and lt[b].get("missing_symbols") is not None), {})
        data = {"name": a["app"], "toolkit": a["toolkit"], "build": a["build"], "backends": " ".join(lt),
                "statuses": " ".join(v["status"] for v in lt.values())}
        data.update({"st" + b.replace("-", ""): lt[b]["status"] for b in lt})
        attrs = " ".join(f"data-{k}='{e(v)}'" for k, v in data.items())
        body.append(f"<tr data-row {attrs}><td><a href='apps/{a['slug']}.html'>{e(a['app'])}</a>"
                    + (" <span class=muted>(by hand)</span>" if a.get("manual") else "")
                    + f"<td>{e(a['toolkit'])}<td>{e(a['build'])}"
                    + "".join(f"<td>{badge(lt.get(b, {}).get('status'))}" for b in present)
                    + f"<td class=num>{e(st.get('missing_symbols', ''))}<td class=num>{e(st.get('missing_frameworks', ''))}"
                    f"<td>{e(newest.get('version', ''))}<td>{e((newest.get('date') or '')[:10])}</tr>")
    body.append("</tbody></table><script>" + FILTER_JS + "</script>")
    body.append("<p class=muted>Missing symbols are the app's strong imports that the PureDarwin system tree does not "
                "export, from a static check of every Mach-O file in the app. Missing libraries are whole frameworks and "
                "libraries it links that the tree does not have. See <a href='about.html'>About</a> for the statuses.</p>")
    return page("Apps", "\n".join(body), "apps")


def backend_line(b):
    k = b["kind"]
    bits = [BACKEND_NAMES.get(k, k)]
    if k == "pd-vm":
        bits.append(f"image {e(b.get('image', ''))}")
    if b.get("pdlinux_commit"):
        bits.append(f"pdlinux {e(b['pdlinux_commit'][:12])}")
    if b.get("puredarwin_commit"):
        bits.append(f"PureDarwin {e(b['puredarwin_commit'][:12])}")
    if b.get("reported_by"):
        bits.append(f"reported by {e(b['reported_by'])}")
    return ", ".join(bits)


def app_page(a, results):
    body = [f"<p><a href='../index.html'>All apps</a></p><h1>{e(a['app'])}</h1>",
            f"<p>{e(a['toolkit'])}, {e(BUILD_NAMES.get(a['build'], a['build']))}"
            + (", tested by hand with its own script" if a.get("manual") else "") + ".</p>"]
    src = next((r.get("source_url") for r in results if r.get("source_url")), "")
    if src and src.startswith("http"):
        body.append(f"<p>Upstream: <a href='{e(src)}'>{e(src)}</a></p>")
    for kind, lt in a["latest"].items():
        r = next(r for r in results if r["_file"] == lt["file"])
        body.append(f"<h2>{BACKEND_NAMES.get(kind, kind)}</h2><div class=card><p>{badge(r['status'])} "
                    f"version {e(r['version'] or 'unknown')}, {e(r['date'][:16].replace('T', ' '))} UTC, {backend_line(r['backend'])}</p>")
        if r.get("notes"):
            body.append(f"<p>{e(r['notes'])}</p>")
        rt = r.get("runtime") or {}
        facts = []
        if rt.get("first_dyld"):
            facts.append(f"first dyld error: <code>{e(rt['first_dyld'])}</code>")
        if rt.get("exit") is not None:
            facts.append(f"exit code {e(rt['exit'])}")
        if rt.get("alive_after"):
            facts.append(f"still running after {e(rt['alive_after'])} s")
        if rt.get("changed") is not None:
            facts.append(f"{e(rt['changed'])}% of the screen changed")
        if rt.get("unrecognized"):
            facts.append(f"{len(rt['unrecognized'])} unrecognized selectors")
        if facts:
            body.append("<p>" + ", ".join(facts) + ".</p>")
        if rt.get("exceptions"):
            body.append("<details><summary>Exceptions</summary><pre>" + e("\n".join(rt["exceptions"])) + "</pre></details>")
        if rt.get("unrecognized"):
            body.append("<details><summary>Unrecognized selectors</summary><pre>" + e("\n".join(rt["unrecognized"])) + "</pre></details>")
        if r.get("screenshot"):
            body.append(f"<div class=shots><figure><a href='../data/{e(r['screenshot'])}'><img src='../data/{e(r['screenshot'])}' "
                        f"alt='{e(a['app'])} on {BACKEND_NAMES.get(kind, kind)}' loading=lazy></a>"
                        f"<figcaption>After the settle time</figcaption></figure></div>")
        if r.get("log"):
            body.append(f"<p><a href='../data/{e(r['log'])}'>Log</a> and <a href='../data/{e(r['_file'])}'>result JSON</a></p>")
        else:
            body.append(f"<p><a href='../data/{e(r['_file'])}'>Result JSON</a></p>")
        s = r.get("static")
        if s and (s.get("missing_libraries") or s.get("missing_symbols")):
            body.append(f"<h3>Missing from PureDarwin</h3><p>{s.get('missing_symbol_count', 0)} symbols in "
                        f"{len(s.get('missing_symbols', {}))} frameworks and libraries, and "
                        f"{len(s.get('missing_libraries', []))} libraries that are not there at all, "
                        f"over {s.get('macho_files', '?')} Mach-O files.</p>")
            if s.get("missing_libraries"):
                body.append("<ul>" + "".join(f"<li><code>{e(p)}</code>" for p in s["missing_libraries"]) + "</ul>")
            body.append("<table><tr><th>Framework or library<th>Missing symbols<th></tr>")
            for lib, syms in sorted(s.get("missing_symbols", {}).items(), key=lambda kv: -len(kv[1])):
                body.append(f"<tr><td>{e(lib)}<td class=num>{len(syms)}<td><details><summary>show</summary><code>"
                            + "<br>".join(e(x) for x in syms) + "</code></details></tr>")
            body.append("</table>")
        body.append("</div>")
    if not a["latest"]:
        body.append("<p>No results yet.</p>")
    body.append(app_timeline(results))
    if results:
        body.append("<h2>History</h2><table><tr><th>Date<th>Run<th>Tested on<th>Build<th>Version<th>Status<th>Missing symbols<th>Files</tr>")
        for r in results:
            files = [f"<a href='../data/{e(r['_file'])}'>json</a>"]
            if r.get("log"):
                files.append(f"<a href='../data/{e(r['log'])}'>log</a>")
            if r.get("screenshot"):
                files.append(f"<a href='../data/{e(r['screenshot'])}'>screenshot</a>")
            body.append(f"<tr><td>{e(r['date'][:10])}<td>{e(r['run'])}<td>{e(backend_line(r['backend']))}<td>{e(r['build'])}"
                        f"<td>{e(r['version'])}<td>{badge(r['status'])}<td class=num>{e((r.get('static') or {}).get('missing_symbol_count', ''))}"
                        f"<td>{' '.join(files)}</tr>")
        body.append("</table>")
    return page(a["app"], "\n".join(body), "apps", 1)


def key(name):
    """AppKit.framework, AppKit, libbz2 and bz2 to one lookup key."""
    return re.sub(r"^lib|\.framework$", "", name).lower()


def frameworks_page(inv, idx, results_by_file):
    # which apps' newest results lack each framework or some of its symbols
    need = {}
    for a in idx["apps"]:
        for lt in a["latest"].values():
            s = (results_by_file.get(lt["file"]) or {}).get("static") or {}
            for n in s.get("missing_frameworks", []):
                need.setdefault(key(n), {})[a["app"]] = "absent"
            for n in s.get("missing_symbols", {}):
                need.setdefault(key(n), {}).setdefault(a["app"], "symbols")
    body = ["<h1>Framework coverage</h1>",
            "<p class=lead>Every framework and /usr/lib library in the macOS SDK, set against what PureDarwin builds. "
            "tools/compat/inventory.py reads only the SDK's .tbd export lists, never its headers, and compares them with "
            "the exports of the built system tree. Apps lists the tested apps whose newest result lacks the library or "
            "some of its symbols.</p>",
            "<ul><li>implemented: real code for at least a quarter of the exports"
            "<li>partial: real code, for less than a quarter of the exports<li>shimmed: present, but most functions are tiny stubs"
            "<li>forwarded: most of what it exports comes from a re-exported library<li>missing: not built</ul>"]
    if not inv:
        body.append("<p>No inventory in this database yet. Run inventory.py with --json DB/inventory.json.</p>")
        return page("Frameworks", "\n".join(body), "frameworks")
    counts = {}
    for r in inv:
        k = ("frameworks" if r["name"].endswith(".framework") else "libraries", r["status"])
        counts[k] = counts.get(k, 0) + 1
    sts = ["implemented", "partial", "shimmed", "forwarded", "missing"]
    body.append("<table style='width:auto'><tr><th>" + "".join(f"<th>{s}" for s in sts) + "</tr>")
    for kind in ("frameworks", "libraries"):
        body.append(f"<tr><td>{kind}" + "".join(f"<td class=num>{counts.get((kind, s), 0)}" for s in sts) + "</tr>")
    body.append("</table><div class=filters><label>Search<input data-filter=q size=16></label>"
                "<label>Status<select data-filter=status><option value=''>all</option>"
                + "".join(f"<option>{s}</option>" for s in sts) + "</select></label></div>")
    body.append("<table><thead><tr><th>Name<th>Status<th>Coverage<th>Exported / SDK<th>Apps</tr></thead><tbody>")
    order = {s: i for i, s in enumerate(sts)}
    good = {"implemented": "good", "partial": "fair", "shimmed": "fair", "forwarded": "fair", "missing": "bad"}
    for r in sorted(inv, key=lambda r: (not r["name"].endswith(".framework"), order.get(r["status"], 9), r["name"].lower())):
        apps = need.get(key(r["name"]), {})
        al = ", ".join(f"<a href='apps/{compatdb.slug(n)}.html'>{e(n)}</a>" + (" (absent)" if v == "absent" else "")
                       for n, v in sorted(apps.items(), key=lambda kv: kv[0].lower()))
        body.append(f"<tr data-row data-name='{e(r['name'])}' data-statuses='{e(r['status'])}'><td>{e(r['name'])}"
                    f"<td><span class='st {good.get(r['status'], 'none')}'>{e(r['status'])}</span><td class=num>{e(r['pct'])}%"
                    f"<td class=num>{e(r['exported'])} / {e(r['sdk_symbols'])}<td>{al}</tr>")
    body.append("</tbody></table><script>" + FILTER_JS + "</script>")
    return page("Frameworks", "\n".join(body), "frameworks")


COMMIT_URL = "https://github.com/PureDarwin/PureDarwin/commit/{}"


def series(results):
    """Results grouped by commit, oldest commit first: [(commit, date, [results])]."""
    by = {}
    for r in results:
        b = r["backend"]
        c = b.get("puredarwin_commit") or "unknown"
        if c == "unknown":
            continue
        e = by.setdefault(c, [c, b.get("commit_date") or "", []])
        e[1] = e[1] or b.get("commit_date") or ""
        e[2].append(r)
    return sorted(by.values(), key=lambda x: (x[1] or r_date(x[2])))


def r_date(rs):
    return min(r["date"] for r in rs)


def per_app_static(rs):
    """Per app the static check of one commit, from a static result first, then any other."""
    out = {}
    for r in sorted(rs, key=lambda r: r["backend"]["kind"] != "static"):
        if r.get("static") and r["app"] not in out:
            out[r["app"]] = r["static"]
    return out


def history_page(results, apps_n):
    ser = series(results)
    body = ["<h1>History</h1>", "<p class=lead>Results by PureDarwin commit, oldest on the left. Each bar or point links to "
            "the commit. Older commits only have the static check, recorded by tools/compat/backfill.py from a system tree "
            "built at that commit, so their missing-symbol counts are real but they have no run status.</p>"]
    if not ser:
        body.append("<p>No results with a commit yet.</p>")
        return page("History", "\n".join(body), "history")
    lab = lambda c, d: (d or "")[:10] or c[:8]
    for kind in compatdb.BACKENDS:
        pts = []
        for c, d, rs in ser:
            best = {}
            for r in rs:
                if r["backend"]["kind"] == kind and r["status"] != "skipped":
                    best.setdefault(r["app"], r["status"])
            if best:
                counts = {}
                for st in best.values():
                    counts[st] = counts.get(st, 0) + 1
                pts.append((lab(c, d), COMMIT_URL.format(c), f"{c[:12]} {d[:10]}: " + ", ".join(f"{n} {s}" for s, n in counts.items()), counts))
        if pts:
            body.append(f"<h2>Apps per status on {BACKEND_NAMES[kind]}</h2>")
            body.append(charts.stacked_bars(pts, compatdb.STATUSES, f"Apps per status on {BACKEND_NAMES[kind]} by commit"))
    tot, fw = [], {}
    for i, (c, d, rs) in enumerate(ser):
        st = per_app_static(rs)
        tot.append((lab(c, d), COMMIT_URL.format(c), f"{c[:12]} {d[:10]}: {sum(s.get('missing_symbol_count', 0) for s in st.values())} missing over {len(st)} apps",
                    sum(s.get("missing_symbol_count", 0) for s in st.values()) if st else None))
        for s in st.values():
            for f, syms in s.get("missing_symbols", {}).items():
                fw.setdefault(f, [0] * len(ser))[i] += len(syms)
            for f in s.get("missing_frameworks", []):
                fw.setdefault(f, [0] * len(ser))
        if not st:
            for v in fw.values():
                v[i] = None
    body.append("<h2>Missing symbols, all apps</h2>")
    body.append(charts.line(tot, "Missing symbols over all apps by commit"))
    body.append("<h2>Missing symbols per framework</h2><table style='width:auto'><tr><th>Framework or library<th>Over time<th>First<th>Now</tr>")
    for f, v in sorted(fw.items(), key=lambda kv: -(next((x for x in reversed(kv[1]) if x is not None), 0))):
        known = [x for x in v if x is not None]
        if not known:
            continue
        body.append(f"<tr><td>{e(f)}<td>{charts.sparkline(v, f + ' missing symbols by commit')}<td class=num>{known[0]}<td class=num>{known[-1]}</tr>")
    body.append("</table>")
    body.append("<h2>Commits</h2><table><tr><th>Date<th>Commit<th>Results</tr>" + "".join(
        f"<tr><td>{e(d[:10])}<td><a href='{COMMIT_URL.format(c)}'><code>{e(c[:12])}</code></a><td class=num>{len(rs)}</tr>" for c, d, rs in reversed(ser)) + "</table>")
    return page("History", "\n".join(body), "history")


def app_timeline(results):
    """Status strips per backend and the missing-symbol line for one app, each point to its commit and files."""
    ser = series(results)
    if len(ser) < 2:
        return ""
    lab = lambda c, d: (d or "")[:10] or c[:8]
    out = ["<h2>Over time</h2>"]
    for kind in compatdb.BACKENDS:
        pts = []
        for c, d, rs in ser:
            r = next((r for r in sorted(rs, key=lambda r: r["date"], reverse=True) if r["backend"]["kind"] == kind), None)
            href = f"../data/{r.get('log') or r['_file']}" if r else COMMIT_URL.format(c)
            pts.append((lab(c, d), href, f"{c[:12]} {d[:10]}: {r['status'] if r else 'not run'}", r["status"] if r else None))
        if any(p[3] for p in pts):
            out.append(f"<p>{BACKEND_NAMES[kind]}</p>" + charts.status_strip(pts, f"Status on {BACKEND_NAMES[kind]} by commit"))
    pts = []
    for c, d, rs in ser:
        st = per_app_static(rs)
        v = next(iter(st.values()), {}).get("missing_symbol_count") if st else None
        pts.append((lab(c, d), COMMIT_URL.format(c), f"{c[:12]} {d[:10]}: {v} missing symbols", v))
    if any(p[3] is not None for p in pts):
        out.append("<p>Missing symbols</p>" + charts.line(pts, "Missing symbols by commit", h=160))
    return "\n".join(out)


def about_page():
    rows = [("ok", "a command line tool ran and exited 0"), ("works", "a person checked the screenshot and it shows the app's main window drawn correctly"), ("launches", "the app is still running after the settle time and a window with content is on screen"),
            ("no-window", "still running, but nothing new on screen"), ("hang", "a command line tool did not finish in time"),
            ("exited", "it quit by itself before the settle time"), ("exception", "it stopped on an uncaught Objective-C exception"),
            ("crashed", "it died on a signal"), ("dyld-error", "dyld could not load a library or bind a symbol"),
            ("install-failed", "the app could not be put on the test system"), ("fetch-failed", "the download or the build failed"),
            ("skipped", "not run on this backend")]
    body = ["<h1>About these results</h1>", FRAMING,
            "<h2>How apps are tested</h2>"
            "<p>tools/compat/compat.py in the PureDarwin tree fetches each app in tools/compat/apps.json, or builds it from "
            "source with nix when the entry says so. It first checks every Mach-O file in the app against the system tree "
            "and lists the imports nothing there exports. Then it runs the app on one or both backends.</p>"
            "<ul><li>PureDarwin VM: the desktop image (image-wayland) boots in QEMU with KVM, the app is copied in and started "
            "from a shell on the serial console, and a screenshot is taken after the settle time."
            "<li>pdlinux: the app starts on PureDarwin's userland on a Linux host, on a private X display of its own, with "
            "launchd from the same system tree."
            "<li>Brackish: a separate project by Tristan Ross, licensed Apache-2.0, that runs Mac apps on Linux in a "
            "Wine-like way. It replaces launchd and does things its own way instead of running the whole PureDarwin system. "
            "Its results here are reported by its author and are not run by compat.py yet.</ul>"
            "<p>Some apps, such as Microsoft Word and Steam, need setup that is not automated yet. They are run with their own "
            "scripts and their results are recorded by hand with compat.py --record. Their pages say so.</p>",
            "<h2>Statuses</h2><table style='width:auto'>"
            + "".join(f"<tr><td>{badge(s)}<td>{e(t)}</tr>" for s, t in rows) + "</table>",
            "<h2>Data</h2><p>data/index.json lists every app with its newest result per backend and its history. Each result "
            "is a file of its own in data/apps/. The formats are described by the JSON schemas in tools/compat/schema/.</p>",
            "<p>The apps are third-party software, tested as they are and never modified. Screenshots show the apps' own "
            "content and belong to their authors.</p>"]
    return page("About", "\n".join(body), "about")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--db", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--apps", default=os.path.join(HERE, "apps.json"))
    ap.add_argument("--inventory", help="inventory.py --json output, default DB/inventory.json")
    ap.add_argument("--docs-url", help="the docs' address for the header links, e.g. https://puredarwin.org/")
    a = ap.parse_args()
    global DOCS_URL
    if a.docs_url:
        DOCS_URL = a.docs_url if a.docs_url.endswith("/") else a.docs_url + "/"
    apps = json.load(open(a.apps))["apps"]
    idx = compatdb.build_index(a.db, apps)
    results = compatdb.load_all(a.db)
    by_file = {r["_file"]: r for r in results}
    invp = a.inventory or os.path.join(a.db, "inventory.json")
    inv = json.load(open(invp)) if os.path.exists(invp) else None

    # build next to OUT, then swap it in, so a server never sees a half-written site
    final = os.path.abspath(a.out.rstrip("/"))
    out = final + ".new"
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(os.path.join(out, "apps"))
    shutil.copytree(os.path.join(a.db, "apps"), os.path.join(out, "data", "apps")) if os.path.isdir(os.path.join(a.db, "apps")) \
        else os.makedirs(os.path.join(out, "data"))
    shutil.copy(os.path.join(a.db, "index.json"), os.path.join(out, "data", "index.json"))
    if inv:
        shutil.copy(invp, os.path.join(out, "data", "inventory.json"))
    open(os.path.join(out, "style.css"), "w").write(CSS.lstrip())
    open(os.path.join(out, "index.html"), "w").write(index_page(idx, by_file))
    open(os.path.join(out, "frameworks.html"), "w").write(frameworks_page(inv, idx, by_file))
    open(os.path.join(out, "about.html"), "w").write(about_page())
    open(os.path.join(out, "history.html"), "w").write(history_page(results, len(idx["apps"])))
    for ent in idx["apps"]:
        rs = sorted((r for r in results if r["app"] == ent["app"]), key=lambda r: (r["date"], r["run"]), reverse=True)
        open(os.path.join(out, "apps", ent["slug"] + ".html"), "w").write(app_page(ent, rs))
    old = final + ".old"
    if os.path.isdir(old):
        shutil.rmtree(old)
    if os.path.isdir(final):
        os.rename(final, old)
    os.rename(out, final)
    if os.path.isdir(old):
        shutil.rmtree(old)
    print(f"site: {len(idx['apps'])} apps, {len(results)} results, written to {final}", file=sys.stderr)


if __name__ == "__main__":
    main()
