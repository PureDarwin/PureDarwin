# compatdb.py - the compatibility database: one result file per app per run, and the index over them
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# The database is a directory outside the source tree:
#   index.json                      the aggregated index, rebuilt from the result files
#   inventory.json                  inventory.py --json output, for the framework coverage page (optional)
#   apps/<slug>/<run>-<backend>.json  one result, with .png and .log next to it when there are any
# Results are only ever added, a run id is new for every run, so the history per commit can always be rebuilt.
# The formats are described in schema/*.schema.json.
import datetime, json, os, re, shutil

RESULT_SCHEMA = "puredarwin-compat-result/1"
INDEX_SCHEMA = "puredarwin-compat-index/1"
STATUSES = ["ok", "works", "launches", "no-window", "hang", "exited", "exception", "crashed", "dyld-error",
            "install-failed", "fetch-failed", "skipped"]
# the backend kind is a free string, these are the known ones in display order
BACKENDS = ["pd-vm", "pdlinux", "brackish"]
# static: only the static check against a system tree, what backfill.py records for older commits
KINDS = BACKENDS + ["static"]


def slug(name):
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")


def now():
    return datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat()


def result(app, backend, run, status, static=None, runtime=None, notes="", date=None, tested_by="compat.py"):
    """A result record in RESULT_SCHEMA. app is its apps.json entry, backend a dict with kind and commits."""
    return {"schema": RESULT_SCHEMA, "app": app["name"], "version": app.get("_version") or app.get("version", ""),
            "toolkit": app.get("toolkit", ""), "build": app.get("build", "binary"),
            "backend": backend, "status": status, "run": run, "date": date or now(), "tested_by": tested_by,
            "source_url": app.get("_url") or app.get("url") or (f"https://github.com/{app['github']}" if "github" in app else ""),
            "static": static, "runtime": runtime, "screenshot": None, "log": None, "notes": notes}


def write(db, rec, screenshot=None, log=None):
    """Store rec with copies of its screenshot and log, returns the result file's path."""
    d = os.path.join(db, "apps", slug(rec["app"]))
    os.makedirs(d, exist_ok=True)
    base = f"{rec['run']}-{rec['backend']['kind']}"
    for key, src, ext in (("screenshot", screenshot, ".png"), ("log", log, ".log")):
        if src and os.path.exists(src):
            shutil.copy(src, os.path.join(d, base + ext))
            rec[key] = f"apps/{slug(rec['app'])}/{base}{ext}"
    p = os.path.join(d, base + ".json")
    if os.path.exists(p):
        raise FileExistsError(f"{p} exists, results are never overwritten")
    with open(p, "w") as f:
        json.dump(rec, f, indent=1)
        f.write("\n")
    return p


def load_all(db):
    out = []
    root = os.path.join(db, "apps")
    if not os.path.isdir(root):
        return out
    for a in sorted(os.listdir(root)):
        for f in sorted(os.listdir(os.path.join(root, a))):
            if f.endswith(".json"):
                try:
                    r = json.load(open(os.path.join(root, a, f)))
                except ValueError:
                    continue
                if r.get("schema") == RESULT_SCHEMA:
                    r["_file"] = f"apps/{a}/{f}"
                    out.append(r)
    return out


def build_index(db, apps=None):
    """index.json: per app its newest result per backend and the list of all its results, newest first."""
    by = {}
    for r in load_all(db):
        by.setdefault(r["app"], []).append(r)
    meta = {a["name"]: a for a in (apps or [])}
    entries = []
    for name in sorted(set(by) | set(meta), key=str.lower):
        rs = sorted(by.get(name, []), key=lambda r: (r["date"], r["run"]), reverse=True)
        a = meta.get(name, {})
        latest = {}
        for r in rs:
            if r["backend"]["kind"] == "static":
                continue
            latest.setdefault(r["backend"]["kind"], {k: r[k] for k in ("status", "version", "run", "date", "build", "screenshot")}
                              | {"file": r["_file"], "missing_symbols": (r.get("static") or {}).get("missing_symbol_count"),
                                 "missing_frameworks": len((r.get("static") or {}).get("missing_frameworks") or [])})
        entries.append({"app": name, "slug": slug(name), "toolkit": a.get("toolkit") or (rs[0]["toolkit"] if rs else ""),
                        "build": a.get("build") or (rs[0]["build"] if rs else "binary"),
                        "manual": bool(a.get("manual")), "latest": latest, "history": [r["_file"] for r in rs]})
    idx = {"schema": INDEX_SCHEMA, "generated": now(), "statuses": STATUSES, "backends": BACKENDS, "apps": entries,
           "commits": commits(by)}
    with open(os.path.join(db, "index.json"), "w") as f:
        json.dump(idx, f, indent=1)
        f.write("\n")
    return idx


def commits(by):
    """Every PureDarwin commit with results, oldest first, with its date and the run ids that tested it."""
    seen = {}
    for rs in by.values():
        for r in rs:
            b = r["backend"]
            c = b.get("puredarwin_commit") or "unknown"
            if c == "unknown":
                continue
            e = seen.setdefault(c, {"commit": c, "date": b.get("commit_date", ""), "runs": set()})
            e["date"] = e["date"] or b.get("commit_date", "")
            e["runs"].add(r["run"])
    out = sorted(seen.values(), key=lambda e: e["date"] or "9")
    for e in out:
        e["runs"] = sorted(e["runs"])
    return out
