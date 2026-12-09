#!/usr/bin/env python3
# xcode-acceptance.py - can a tester expand Xcode's .xip on PureDarwin and launch it with no hand-holding?
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# xcode-acceptance XIP OUT [--runner PDLINUX_SHELL] [--tree SYSTEM_TREE] [--seconds N] [--shots 15,45,90,150]
#                          [--xip-tool GUEST_PATH] [--no-expand] [--only clean,all,...] [--keep]
#
# In pdlinux, from scratch:
#   1. a fresh shell root under OUT/root whose /Applications is empty, and `xip --expand` of XIP inside it
#   2. Xcode launched with no environment workarounds (the "clean" run), screenshots at fixed times
#   3. the same with every workaround ("all") and with all but one, one run for each ("no-<name>"),
#      which tells which workarounds are still needed
# OUT/report.md is the short report, OUT/<run>/ holds each run's log, window list and screenshots.
# The expanded Xcode (about 12 GB) is deleted at the end unless --keep is given.

import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import time

WORKAROUNDS = [
    # name, guest environment, Xcode arguments
    ("PD_DYLD_MISSING_OK", {"PD_DYLD_MISSING_OK": "1"}, []),
    ("PD_OBJC_UNRECOGNIZED", {"PD_OBJC_UNRECOGNIZED": "continue"}, []),
    ("btpreload", {"DYLD_INSERT_LIBRARIES": "@BTPRELOAD@"}, []),
    ("-DVTSkipFirstLaunchFrameworkVersionChecking", {}, ["-DVTSkipFirstLaunchFrameworkVersionChecking", "YES"]),
    ("-IDEFirstLaunchSuppressPlatformChooser", {}, ["-IDEFirstLaunchSuppressPlatformChooser", "YES"]),
]

# the stages in order, each with what shows it: a window title or a line in the logs
STAGES = [
    ("launched", None, r"."),
    ("licence dialog", r"Licen[cs]e", r"IDELicense|DVTLicense|LicenseAgreement|xcodebuild -license"),
    ("first-launch window", r"Platforms|Components|Get Started", r"IDEFirstLaunchController|PlatformsFirstLaunch|showFirstLaunchExperience"),
    ("What's New", r"What.s New", r"WhatsNew"),
    ("Welcome", r"Welcome to Xcode", r"IDEWelcomeWindow|WelcomeWindowController"),
    ("new project", r"Choose a template|Choose options", r"IDETemplateChooser|IDENewProject"),
    ("build", r"Build Succeeded", r"\*\* BUILD SUCCEEDED \*\*"),
    ("run output", None, r"PD_ACCEPTANCE_RUN_OUTPUT"),
]

CRASH = [
    r"(Symbol not found|Library not loaded):[^\n]*",
    r"dyld\[\d+\]: missing symbol[^\n]*",
    r"[^\n]*unrecognized selector sent to[^\n]*",
    r"[^\n]*Terminating app due to uncaught exception[^\n]*",
    r"signal \d+ addr[^\n]*",
    r"XCODE_EXIT=(13[0-9]|1[4-9][0-9])",
]


def log(*a):
    print("xcode-acceptance:", *a, file=sys.stderr, flush=True)


def free_display():
    for d in range(140, 200):
        if not os.path.exists(f"/tmp/.X11-unix/X{d}") and not os.path.exists(f"/tmp/.X{d}-lock"):
            return d
    raise SystemExit("no free X display")


def make_root(tree, root):
    """A shell root that is the system tree except for an empty, writable /Applications."""
    os.makedirs(root, exist_ok=True)
    for name in os.listdir(tree):
        dst = os.path.join(root, name)
        if name == "Applications":
            os.makedirs(dst, exist_ok=True)
            # the apps the tree ships stay visible, Xcode goes in beside them
            for app in os.listdir(os.path.join(tree, name)):
                link = os.path.join(dst, app)
                if os.path.islink(link):
                    os.unlink(link)
                if not os.path.lexists(link):
                    os.symlink(os.path.join(tree, name, app), link)
        else:
            if os.path.islink(dst):
                os.unlink(dst)
            if not os.path.lexists(dst):
                os.symlink(os.path.join(tree, name), dst)


def guest(a, run, script, display, seconds, shots=(), measure=False):
    """Runs a shell script in one pdlinux session on a private Xvfb, taking screenshots at the given times."""
    os.makedirs(os.path.join(run, "home"), exist_ok=True)
    os.makedirs(os.path.join(run, "state"), exist_ok=True)
    env = dict(os.environ, PD_RUN=os.path.join(run, "state"), PD_SHELL_ROOT=a.root, HOME=os.path.join(run, "home"),
               PD_X11="1", DISPLAY=f":{display}")
    xvfb = subprocess.Popen(["Xvfb", f":{display}", "-screen", "0", "1280x800x24", "-nolisten", "tcp"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1)
    out = open(os.path.join(run, "session.log"), "w")
    start = time.time()
    cmd = ["timeout", str(seconds), a.runner]
    if measure:
        cmd = ["time", "-f", "HOST_MAXRSS_KB=%M HOST_WALL=%e"] + cmd
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=out,
                         stderr=subprocess.STDOUT, env=env, start_new_session=True)
    p.stdin.write(script.encode())
    p.stdin.close()
    taken = []
    windows = []
    for t in shots:
        while time.time() - start < t and p.poll() is None:
            time.sleep(0.5)
        if p.poll() is not None:
            break
        png = os.path.join(run, f"s-{t:03d}.png")
        subprocess.run(["import", "-display", f":{display}", "-window", "root", png],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        w = subprocess.run(["xwininfo", "-display", f":{display}", "-root", "-tree"], capture_output=True, text=True).stdout
        names = sorted(set(re.findall(r'^\s+0x[0-9a-f]+ "([^"]+)"', w, re.M)))
        windows.append((t, names))
        if os.path.exists(png):
            taken.append(os.path.basename(png))
    p.wait()
    elapsed = time.time() - start
    out.close()
    xvfb.send_signal(signal.SIGTERM)
    xvfb.wait()
    with open(os.path.join(run, "windows.txt"), "w") as f:
        for t, names in windows:
            f.write(f"{t}s: {' | '.join(names) or '(no named windows)'}\n")
    return p.returncode, elapsed, taken, windows


def gather_logs(run):
    text = ""
    for dirpath, _, files in os.walk(run):
        for fn in files:
            if fn.endswith((".log", ".txt")) and fn != "windows.txt":
                try:
                    text += open(os.path.join(dirpath, fn), errors="replace").read() + "\n"
                except OSError:
                    pass
    return text


def classify(run, windows):
    text = gather_logs(run)
    titles = " | ".join(n for _, names in windows for n in names)
    reached = []
    for name, title_re, log_re in STAGES:
        hit = False
        if title_re and re.search(title_re, titles):
            hit = True
        if name == "launched":
            hit = "XCODE_START" in text and "XCODE_EXIT=127" not in text
        elif log_re and re.search(log_re, text):
            hit = True
        if hit:
            reached.append(name)
    furthest = reached[-1] if reached else "not launched"
    first = None
    for pat in CRASH:
        m = re.search(pat, text)
        if m:
            first = (m.start(), m.group(0).strip())
            break
    bt = os.path.join(run, "state", "pdlinux-state", "tmp", "bt.txt")
    frames = []
    if os.path.exists(bt):
        frames = [l.strip() for l in open(bt, errors="replace") if re.search(r"/(Applications|System)/\S+ \S+\+0x", l)][:3]
    exitm = re.search(r"XCODE_EXIT=(\d+)", text)
    missing = sorted(set(re.findall(r"missing symbol (\S+)", text)))
    crash = first[1] if first else None
    if frames:
        crash = (crash + " at " if crash else "") + " <- ".join(re.sub(r"^\d+\s+0x[0-9a-f]+\s+\S*/", "", f) for f in frames)
    return furthest, reached, crash, exitm.group(1) if exitm else "timeout", missing


def xcode_script(env, args):
    exports = "".join(f"export {k}='{v}'\n" for k, v in env.items())
    return ("unset PD_DYLD_MISSING_OK PD_OBJC_UNRECOGNIZED DYLD_INSERT_LIBRARIES\n" + exports +
            "echo XCODE_START\n"
            "/Applications/Xcode.app/Contents/MacOS/Xcode " + " ".join(args) + "\n"
            "echo XCODE_EXIT=$?\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("xip")
    ap.add_argument("out")
    ap.add_argument("--runner", default=os.environ.get("PDLINUX_SHELL", os.path.expanduser("~/pd-combine/runner/bin/pdlinux-shell")))
    ap.add_argument("--tree", default=os.environ.get("PD_ACCEPTANCE_TREE", ""), help="the pdlinux system tree")
    ap.add_argument("--btpreload", default=os.environ.get("PD_BTPRELOAD", "/Volumes/Linux" + os.path.expanduser("~/.cache/pd-compat/apps/btpreload.dylib")))
    ap.add_argument("--xip-tool", default="/usr/bin/xip", help="the xip the guest runs, default the tree's own")
    ap.add_argument("--seconds", type=int, default=180)
    ap.add_argument("--shots", default="15,45,90,150")
    ap.add_argument("--no-expand", action="store_true", help="reuse OUT/root/Applications/Xcode.app")
    ap.add_argument("--only", default="", help="runs to do: clean,all,no-<workaround>")
    ap.add_argument("--keep", action="store_true", help="keep the expanded Xcode")
    a = ap.parse_args()
    if not a.tree:
        raise SystemExit("--tree (or PD_ACCEPTANCE_TREE) names the pdlinux system tree")
    a.out = os.path.abspath(a.out)
    a.root = os.path.join(a.out, "root")
    xip = os.path.abspath(a.xip)
    shots = [int(s) for s in a.shots.split(",") if s]
    os.makedirs(a.out, exist_ok=True)
    report = ["# Xcode acceptance", "", f"- archive: `{os.path.basename(xip)}` ({os.path.getsize(xip) / 1e9:.2f} GB)",
              f"- system tree: `{os.path.realpath(a.tree)}`", f"- date: {time.strftime('%Y-%m-%d %H:%M')}", ""]

    # 1. expand
    if a.no_expand:
        make_root(a.tree, a.root)
    else:
        shutil.rmtree(a.root, ignore_errors=True)
        make_root(a.tree, a.root)
        run = os.path.join(a.out, "expand")
        shutil.rmtree(run, ignore_errors=True)
        os.makedirs(run)
        log("expanding", xip)
        script = (f"cd /Applications && {a.xip_tool} --expand '/Volumes/Linux{xip}' ; echo XIP_EXIT=$?\n"
                  "ls -ld /Applications/Xcode.app\n")
        rc, elapsed, _, _ = guest(a, run, script, free_display(), 3600, measure=True)
        text = open(os.path.join(run, "session.log"), errors="replace").read()
        m = re.search(r"XIP_EXIT=(\d+)", text)
        ok = m is not None and m.group(1) == "0"
        rss = re.search(r"HOST_MAXRSS_KB=(\d+)", text)
        report += ["## Expand", "", f"- `xip --expand` in a fresh `/Applications`: {'ok' if ok else 'FAILED'}, "
                   f"{elapsed:.0f} s wall" + (f", {int(rss.group(1)) / 1024:.0f} MiB peak RSS of the largest process" if rss else "")]
        for line in text.splitlines():
            if line.startswith("xip:"):
                report.append(f"- {line}")
        report.append("")
        if not ok:
            report += ["Expansion failed, Xcode was not launched. See `expand/session.log`.", ""]
            open(os.path.join(a.out, "report.md"), "w").write("\n".join(report) + "\n")
            return 1

    # 2. and 3. launches
    runs = [("clean", [])] + [("all", [w[0] for w in WORKAROUNDS])]
    runs += [(f"no-{w[0].lstrip('-')}", [x[0] for x in WORKAROUNDS if x[0] != w[0]]) for w in WORKAROUNDS]
    if a.only:
        want = set(a.only.split(","))
        runs = [r for r in runs if r[0] in want]
    results = {}
    for name, used in runs:
        env, args = {}, []
        for w in WORKAROUNDS:
            if w[0] in used:
                env.update({k: v.replace("@BTPRELOAD@", a.btpreload) for k, v in w[1].items()})
                args += w[2]
        run = os.path.join(a.out, name)
        shutil.rmtree(run, ignore_errors=True)
        os.makedirs(run)
        log("run", name, "with", ", ".join(used) or "no workarounds")
        rc, elapsed, taken, windows = guest(a, run, xcode_script(env, args), free_display(), a.seconds, shots)
        results[name] = classify(run, windows) + (taken, used)

    def row(name):
        furthest, reached, crash, exitc, missing, taken, used = results[name]
        return f"| {name} | {furthest} | {exitc} | {(crash or '-').replace('|', '/')[:160]} | {len(missing)} |"

    report += ["## Launches", "", "| run | furthest stage | exit | first crash or missing symbol | missing symbols |",
               "|---|---|---|---|---|"]
    report += [row(n) for n, _ in runs]
    report.append("")
    if "clean" in results:
        furthest, reached, crash, exitc, missing, taken, _ = results["clean"]
        report += ["## Clean launch (no workarounds)", "", f"- stages reached: {', '.join(reached) or 'none'}",
                   f"- first crash or missing symbol: `{crash or 'none seen'}`", f"- exit: {exitc}",
                   f"- screenshots: {', '.join('clean/' + t for t in taken) or 'none (exited before the first)'}"]
        if missing:
            report.append(f"- first missing symbols: {', '.join('`' + s + '`' for s in missing[:10])}")
        report.append("- new project, build and run are only tried once Welcome is reached")
        report.append("")
    if "all" in results:
        base = STAGES_INDEX(results["all"][0])
        report += ["## Workaround diff", "",
                   "Each run drops one workaround from the full set. Needed means the furthest stage or the exit got worse "
                   "without it.", "", "| workaround | without it | still needed |", "|---|---|---|"]
        for w in WORKAROUNDS:
            n = f"no-{w[0].lstrip('-')}"
            if n not in results:
                continue
            idx = STAGES_INDEX(results[n][0])
            worse = idx < base or (idx == base and results[n][3] != results["all"][3] and results["all"][3] in ("timeout", "0"))
            report.append(f"| `{w[0]}` | {results[n][0]}, exit {results[n][3]} | {'yes' if worse else 'no'} |")
        report.append("")
    open(os.path.join(a.out, "report.md"), "w").write("\n".join(report) + "\n")
    if not a.keep:
        shutil.rmtree(os.path.join(a.root, "Applications", "Xcode.app"), ignore_errors=True)
    print(os.path.join(a.out, "report.md"))
    return 0


def STAGES_INDEX(stage):
    names = [s[0] for s in STAGES]
    return names.index(stage) if stage in names else -1


if __name__ == "__main__":
    sys.exit(main())
