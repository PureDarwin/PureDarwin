# backfill.py - static-check history for older PureDarwin commits, so the coverage graphs start before the first run
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# backfill.py --db DIR [--repo CHECKOUT] [--since 2026-11-01] [--until REV] [--per-day 1 | --every N] [--max 20]
#             [--min-free-gb 20] [--dry-run]
# For each sampled commit: a detached worktree, nix build of .#image-wayland.systemTree with --max-jobs 2, then
# compat.py --static-only against it, recorded as a "static" result keyed by the commit and its date. The worktree,
# the out link and the tree are removed before the next commit, one build at a time. Commits that already have
# static results in DB are skipped, so it can be stopped and run again.
import argparse, datetime, json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import compatdb


def log(*a):
    print("backfill:", *a, file=sys.stderr, flush=True)


def git(repo, *a):
    return subprocess.run(["git", "-C", repo, *a], capture_output=True, text=True, check=True).stdout


def free_gb(path):
    s = os.statvfs(path)
    return s.f_bavail * s.f_frsize / 2**30


def sample(repo, since, until, per_day, every):
    """First-parent commits from since to until, oldest first: the newest of each day, or every Nth."""
    # author dates: a rebase resets committer dates, the author date keeps when the work was done
    lines = git(repo, "log", "--first-parent", "--reverse", "--format=%H %aI", until).split("\n")
    revs = [l.split() for l in lines if l.strip() and l.split()[1][:10] >= since]
    if every:
        out = revs[::every]
        if revs and revs[-1] not in out:
            out.append(revs[-1])
        return out
    days = {}
    for h, d in revs:
        days.setdefault(d[:10], []).append((h, d))
    return [x for d in sorted(days) for x in days[d][-per_day:]]


def done(db):
    return {r["backend"].get("puredarwin_commit") for r in compatdb.load_all(db) if r["backend"]["kind"] == "static"}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--db", required=True)
    ap.add_argument("--repo", default=os.path.abspath(os.path.join(HERE, "../..")))
    ap.add_argument("--since", default=(datetime.date.today() - datetime.timedelta(days=30)).isoformat())
    ap.add_argument("--until", default="HEAD")
    ap.add_argument("--per-day", type=int, default=1)
    ap.add_argument("--every", type=int, default=0, help="every Nth first-parent commit instead of one per day")
    ap.add_argument("--max", type=int, default=20, help="commits per invocation")
    ap.add_argument("--min-free-gb", type=float, default=20)
    ap.add_argument("--work", default=os.path.expanduser("~/.cache/pd-compat/backfill"))
    ap.add_argument("--cache", default=os.path.expanduser("~/.cache/pd-compat/apps"))
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    have = done(a.db)
    todo = [c for c in sample(a.repo, a.since, a.until, a.per_day, a.every) if c[0] not in have][:a.max]
    log(len(todo), "commits to check")
    if a.dry_run:
        for h, d in todo:
            print(h[:12], d)
        return
    os.makedirs(a.work, exist_ok=True)
    for h, d in todo:
        if free_gb(a.work) < a.min_free_gb:
            log(f"stopping, {free_gb(a.work):.0f} GB free is under {a.min_free_gb:.0f}")
            break
        t0 = datetime.datetime.now()
        wt, link = os.path.join(a.work, "wt"), os.path.join(a.work, "tree")
        subprocess.run(["git", "-C", a.repo, "worktree", "remove", "--force", wt], capture_output=True)
        git(a.repo, "worktree", "add", "--detach", "-f", wt, h)
        try:
            subprocess.run(["git", "-C", wt, "submodule", "update", "--init", "-q"], capture_output=True)
            log(h[:12], d, "building the system tree")
            r = subprocess.run(["nix", "build", f"git+file://{wt}?submodules=1#image-wayland.systemTree", "--max-jobs", "2",
                                "-o", link], capture_output=True, text=True)
            if r.returncode:
                log(h[:12], "build failed:", r.stderr.strip().splitlines()[-1:] or "")
                continue
            # the apps list of today, so every point counts the same apps
            subprocess.run([sys.executable, os.path.join(HERE, "compat.py"), "--static-only", "--systree", link, "--db", a.db,
                            "--pd-commit", h, "--commit-date", d, "--cache", a.cache, "--keep-apps",
                            "--out", os.path.join(a.work, "runs")], check=False)
        finally:
            tree = os.path.realpath(link) if os.path.islink(link) else None
            if os.path.islink(link):
                os.remove(link)
            subprocess.run(["git", "-C", a.repo, "worktree", "remove", "--force", wt], capture_output=True)
            # the tree is only needed for this commit, give its space back (it stays when something else holds it)
            if tree:
                subprocess.run(["nix", "store", "delete", tree], capture_output=True)
            log(h[:12], f"took {(datetime.datetime.now() - t0).total_seconds() / 60:.1f} min, {free_gb(a.work):.0f} GB free")
    shutil.rmtree(os.path.join(a.work, "runs"), ignore_errors=True)
    compatdb.build_index(a.db, json.load(open(os.path.join(HERE, "apps.json")))["apps"])


if __name__ == "__main__":
    main()
