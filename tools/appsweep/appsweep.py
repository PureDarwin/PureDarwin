# appsweep.py - boot a PureDarwin image, open every GUI app in turn, screenshot it, build labelled collages and
# flag what looks wrong
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# appsweep.py IMAGE OUTDIR [--size 1280x800] [--baseline DIR] [--only A,B] [--grid 9|12] [--timeout S] [--no-copy]
#             [--overlay DIR]...
#
# The image is copied (reflinked where the filesystem can) and the VM runs on a qcow2 overlay of the copy, so
# the image itself is never written. OUTDIR gets NN-Name.png for every frame, collage-N.png pages, report.md and
# report.json (the flagged apps and why), and sweep.json with every measurement. --overlay DIR copies DIR's tree
# over the guest's / before the sweep, to try a rebuilt app (DIR/Applications/Settings.app) without a new image.
# Wants on PATH: qemu-system-x86_64, qemu-img, qemu-io, mtools. OVMF_FD names OVMF's FV directory.
import argparse, atexit, json, os, re, shutil, signal, subprocess, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "compat"))
sys.path.insert(0, os.environ.get("PD_COMPAT_DIR", ""))
import compat
from compat import VM, TEST_BOOT_ARGS, GUI_ENV, GUI_LAUNCH, read_ppm
try:
    from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageStat
except ImportError:
    # pd-selftest uses the app list and the process helpers on PureDarwin itself, which has no PIL
    Image = None

APP_DIRS = ["/Applications", "/System/Applications", "/Applications/Utilities", "/System/Applications/Utilities"]
CRASH_DIRS = "/Library/Logs/DiagnosticReports ~/Library/Logs/DiagnosticReports"
MENU_H = 26        # the menu bar's height in points, scaled with the screen below
CLOCK_W = 170      # the clock at the menu bar's right end, left out of every comparison
CPU_BUSY = 25.0    # percent of one core still used after settling that counts as busy
DOCK_SLOT = (40, 72)  # how much one more Dock icon widens the Dock


def log(*a):
    print("appsweep:", *a, file=sys.stderr, flush=True)


# ---- the guest

class Sweep:
    def __init__(self, a):
        self.a = a
        self.out = os.path.abspath(a.outdir)
        os.makedirs(self.out, exist_ok=True)
        self.work = os.path.join(self.out, ".vm")
        self.vm = None
        self.copy = None

    def start(self):
        os.makedirs(self.work, exist_ok=True)
        img = os.path.realpath(self.a.image)
        if os.path.isdir(img):
            img = os.path.join(img, sorted(f for f in os.listdir(img) if f.endswith(".img"))[0])
        if not self.a.no_copy:
            self.copy = os.path.join(self.work, "image.img")
            log("copying", img)
            subprocess.run(["cp", "--reflink=auto", "--sparse=always", img, self.copy], check=True)
            os.chmod(self.copy, 0o444)
            img = self.copy
        self.vm = VM(img, os.path.join(self.work, "vm"), boot_args=TEST_BOOT_ARGS, size=self.a.size)
        self.up = self.vm.wait_shell(600)
        if not self.up:
            raise SystemExit("appsweep: the guest shell never came up, see .vm/vm/serial.log")

    def stop(self):
        if self.vm:
            try:
                shutil.copy(os.path.join(self.vm.work, "serial.log"), os.path.join(self.out, "serial.log"))
            except OSError:
                pass
            try:
                # a guest whose shell never answered gets no sync, only the monitor's quit
                if getattr(self, "up", False):
                    self.vm.stop()
                else:
                    self.vm.monitor("quit")
                    self.vm.proc.wait(20)
            except Exception as e:
                log("stop:", e)
            if self.vm.proc.poll() is None:
                self.vm.proc.kill()
                self.vm.proc.wait()
            self.vm = None
        if not self.a.keep_vm:
            shutil.rmtree(self.work, ignore_errors=True)

    def run(self, cmd, timeout=30):
        return self.vm.run(cmd, timeout) or ""

    def gui(self, cmd):
        return f"{GUI_LAUNCH} env {GUI_ENV} {cmd}"

    def frame(self):
        img = self.vm.screendump(os.path.join(self.vm.work, "shot.ppm"))
        if not img:
            return None
        w, h, px = img
        return Image.frombytes("RGB", (w, h), px)

    def key(self, keys):
        self.vm.monitor(f"sendkey {keys}")

    def apps(self):
        # the guest's shell is zsh, where a glob that matches nothing ends the whole line: find instead
        out = self.run("find " + " ".join(APP_DIRS) + " -mindepth 1 -maxdepth 1 -name '*.app' 2>/dev/null | sed 's/^/APP /'", 30)
        found = {l[4:].strip() for l in out.splitlines() if l.startswith("APP /")}
        # a name starting with a dot is a hidden helper, such as .PDAppInstall that opens .pkg files: started on its
        # own it has nothing to show and quits, which is not a failure
        found = {p for p in found if not os.path.basename(p).startswith(".")}
        # in the order of APP_DIRS, then by name
        apps = sorted(found, key=lambda p: (APP_DIRS.index(os.path.dirname(p)) if os.path.dirname(p) in APP_DIRS else 9, p))
        if self.a.only:
            want = {n.strip().lower() for n in self.a.only.split(",")}
            apps = [p for p in apps if name_of(p).lower() in want]
        return apps

    def overlay(self, dirs):
        """Each directory's tree over the guest's /, through an HTTP server the guest reaches at 10.0.2.2."""
        stage = os.path.join(self.work, "overlay")
        os.makedirs(stage, exist_ok=True)
        srv = compat.Serve(stage)
        try:
            for n, d in enumerate(dirs):
                tar = os.path.join(stage, f"o{n}.tar")
                # -h: a nix store tree is mostly symlinks, the guest wants the files
                subprocess.run(["tar", "-chf", tar, "--owner=0", "--group=0", "--mode=u+w", "-C", d, "."], check=True)
                url = f"http://10.0.2.2:{srv.port}/o{n}.tar"
                # the guest's network comes up after the desktop
                for _ in range(60):
                    if "200" in self.run(f"curl -s -o /dev/null -w %{{http_code}} {url}; echo", 15):
                        break
                    time.sleep(2)
                out = self.run(f"curl -sf {url} | sudo -n tar -xf - -C / && echo OVERLAID", 600)
                if "OVERLAID" not in out:
                    raise SystemExit(f"appsweep: could not copy {d} into the guest: {out[-300:]}")
                log("overlaid", d)
        finally:
            srv.close()

    def crashes(self):
        out = self.run(f"ls -1 {CRASH_DIRS} 2>/dev/null", 20)
        return {l.strip() for l in out.splitlines() if l.strip().endswith(".ips") or l.strip().endswith(".crash")}

    def pids(self, path):
        # tagged lines, so nothing the serial line echoes back passes for a PID
        out = self.run(f"pgrep -f '{path}/Contents/MacOS/' | sed 's/^/PID /'", 15)
        return [int(l.split()[1]) for l in out.splitlines() if re.match(r"^PID \d+$", l.strip())]

    def cpu_seconds(self, pid):
        out = self.run(f"ps -o time= -p {pid} | sed 's/^ */CPU /'", 15)
        t = next((l.strip()[4:] for l in out.splitlines() if l.startswith("CPU ")), "")
        m = re.match(r"(?:(\d+)-)?(?:(\d+):)?(\d+):(\d+(?:\.\d+)?)$", t)
        if not m:
            return None
        d, hh, mm, ss = m.groups()
        return int(d or 0) * 86400 + int(hh or 0) * 3600 + int(mm) * 60 + float(ss)

    def kill(self, pids):
        if pids:
            self.run("kill -9 " + " ".join(map(str, pids)) + " 2>/dev/null; true", 15)


def name_of(path):
    return os.path.basename(path)[:-4]


# ---- frames

def scale(img, v):
    return max(1, round(v * img.height / 800))


def changed_mask(base, img, thresh=40):
    d = ImageChops.difference(base, img).convert("L")
    return d.point(lambda v: 255 if v > thresh else 0)


def same_frame(a, b, clock=True):
    """Share of pixels that differ, the clock left out."""
    if a is None or b is None or a.size != b.size:
        return 1.0
    m = changed_mask(a, b)
    if clock:
        ImageDraw.Draw(m).rectangle([a.width - scale(a, CLOCK_W), 0, a.width, scale(a, MENU_H)], fill=0)
    return sum(m.histogram()[255:]) / (a.width * a.height)


def dock_box(img):
    """The Dock's box (x0, y0, x1, y1): the longest horizontal edge in the bottom band is its top border."""
    w, h = img.size
    g = img.convert("L")
    best = (0, 0, 0)
    for y in range(h - scale(img, 110), h - scale(img, 40)):
        a = g.crop((0, y - 2, w, y - 1)).tobytes()
        b = g.crop((0, y, w, y + 1)).tobytes()
        run, start, gap, top = 0, 0, 0, (0, 0)
        for x in range(w):
            if abs(a[x] - b[x]) > 6:
                if run == 0:
                    start = x
                run, gap = x - start + 1, 0
                if run > top[0]:
                    top = (run, start)
            elif run:
                gap += 1
                if gap > 8:
                    run = 0
        if top[0] > best[0]:
            best = (top[0], top[1], y)
    if best[0] < w // 8:
        return None
    return (best[1], best[2], best[1] + best[0], h)


def locate_dock(desk, desk_dock, img):
    """Where the desktop's Dock is in img: its first and last icons are found again by a horizontal search, they are
    opaque, so whatever window lies behind the Dock does not move them. None when either end is not found."""
    x0, y0, x1, y1 = desk_dock
    iy0, iy1 = y0 + (y1 - y0) // 4, y0 + (y1 - y0) * 3 // 4
    tw = scale(img, 60)
    g, d = img.convert("L"), desk.convert("L")
    ends = []
    for tx in (x0 + scale(img, 8), x1 - scale(img, 8) - tw):
        t = d.crop((tx, iy0, tx + tw, iy1))
        best = None
        for off in range(-scale(img, 400), scale(img, 400) + 1):
            if tx + off < 0 or tx + off + tw > img.width:
                continue
            c = ImageChops.difference(t, g.crop((tx + off, iy0, tx + off + tw, iy1)))
            v = sum(ImageStat.Stat(c).mean)
            if best is None or v < best[0]:
                best = (v, off)
            if v < 1:
                break
        ends.append(best)
    if any(e is None or e[0] > 25 for e in ends):
        return None
    return (x0 + ends[0][1], y0, x1 + ends[1][1], y1)


def window_box(desk, img, dock):
    """The box of what changed against the desktop, outside the menu bar and the Dock, and the share it covers."""
    m = changed_mask(desk, img, 48)
    d = ImageDraw.Draw(m)
    d.rectangle([0, 0, img.width, scale(img, MENU_H) - 1], fill=0)
    if dock:
        # with its shadow, which reaches past its box
        pad = scale(img, 14)
        d.rectangle([dock[0] - pad, dock[1] - pad, dock[2] + pad, dock[3]], fill=0)
    # the pointer stays where it was, a small square is not a window
    share = sum(m.histogram()[255:]) / (img.width * img.height)
    box = m.getbbox()
    if not box or share < 0.01:
        return None, share
    # the menu bar row the window sits under is masked, a window that reaches it reaches y=MENU_H
    return box, share


def menubar_box(img):
    """How tall the menu bar is: the first row from the top whose colour departs from the bar's."""
    px = img.load()
    x = img.width // 2
    ref = px[x, 3]
    for y in range(4, scale(img, 60)):
        p = px[x, y]
        if sum(abs(p[i] - ref[i]) for i in range(3)) > 30:
            return y
    return None


def uniform(img, box):
    """Share of the box taken by its most common colour, and its mean brightness."""
    c = img.crop(box).convert("RGB").quantize(colors=16, method=Image.Quantize.MEDIANCUT)
    hist = c.histogram()
    top = max(hist) / max(1, sum(hist))
    bright = ImageStat.Stat(img.crop(box).convert("L")).mean[0]
    return top, bright


# ---- the checks

def check(r, desk, img, desk_dock, desk_bar):
    flags, notes = [], []
    w, h = img.size
    dock = locate_dock(desk, desk_dock, img) if desk_dock else dock_box(img)
    r["dock"] = dock
    box, share = window_box(desk, img, dock or desk_dock)
    r["window_box"], r["changed"] = box, round(share * 100, 2)
    if r.get("exited_early"):
        flags.append(f"exited early (status {r.get('exit')})" if r.get("exit") is not None else "exited early")
    if r.get("new_crashes"):
        flags.append("crash report: " + ", ".join(r["new_crashes"]))
    if not r.get("window_seen"):
        flags.append("no window appeared within %ds" % r["timeout"])
    if r.get("cpu") is not None and r["cpu"] >= CPU_BUSY:
        flags.append(f"still busy after settling: {r['cpu']:.0f}% CPU over {r['cpu_window']}s")
    if r.get("quit") == "killed":
        notes.append("did not quit on Cmd+Q, killed")
    if r.get("leftover"):
        flags.append("desktop not clean after quitting (%.1f%% of the screen still differs)" % r["leftover"])
    top, bright = uniform(img, (0, 0, w, h))
    if bright < 12:
        flags.append("the frame is black")
    elif top > 0.97:
        flags.append("the frame is one colour")
    # a window over nearly all the screen is a capture overlay or a full-screen window, which may cover the Dock
    overlay = bool(box) and (box[2] - box[0]) * (box[3] - box[1]) > w * h * 0.55
    if overlay:
        notes.append("covers the whole screen, placement and Dock checks skipped")
    if box and not overlay:
        x0, y0, x1, y1 = box
        wt, wb = uniform(img, box)
        r["window_uniform"], r["window_brightness"] = round(wt, 3), round(wb, 1)
        if wb < 12:
            flags.append("the window is black")
        elif wt > 0.985 and (x1 - x0) * (y1 - y0) > w * h * 0.05:
            flags.append("the window is blank (one colour)")
        bar = desk_bar or scale(img, MENU_H)
        if y0 <= bar + 1 and x1 - x0 < w - 4:
            flags.append(f"window reaches the menu bar (top at y={y0})")
        edges = [n for n, v in (("left", x0 <= 0), ("right", x1 >= w), ("bottom", y1 >= h)) if v]
        if edges:
            flags.append("window runs off the screen at the " + " and ".join(edges) + f" edge ({x0},{y0})-({x1},{y1})")
        d = dock or desk_dock
        if d and y1 > d[1] + 2 and x0 < d[2] and x1 > d[0]:
            flags.append(f"window extends under the Dock (window bottom y={y1}, Dock top y={d[1]})")
    if overlay:
        pass
    elif desk_dock and dock:
        dc = (desk_dock[0] + desk_dock[2]) / 2
        c = (dock[0] + dock[2]) / 2
        grow = (dock[2] - dock[0]) - (desk_dock[2] - desk_dock[0])
        if abs(c - dc) > 4:
            flags.append(f"Dock off centre: centre x={c:.0f}, desktop x={dc:.0f}")
        if DOCK_SLOT[0] <= grow <= DOCK_SLOT[1]:
            notes.append("one more Dock icon while running (not in the Dock)")
        elif abs(grow) > 4:
            flags.append(f"Dock width changed by {grow}px")
    elif desk_dock and not dock:
        flags.append("Dock not found where the desktop had it")
    bar = menubar_box(img)
    r["menubar_h"] = bar
    if desk_bar and bar != desk_bar and not overlay:
        flags.append(f"menu bar height changed: {bar}px, desktop {desk_bar}px")
    # the status items left of the clock stay as they were whatever app is in front, the clock's width moves them
    sx0, sx1, mh = w - scale(img, 250), w - scale(img, CLOCK_W), scale(img, MENU_H) - 2
    if sx1 > sx0 and not overlay:
        t = desk.crop((sx0, 2, sx1, mh)).convert("L")
        best = min(sum(ImageStat.Stat(ImageChops.difference(t, img.crop((sx0 + o, 2, sx1 + o, mh)).convert("L"))).mean)
                   for o in range(-scale(img, 40), scale(img, 40) + 1) if sx0 + o >= 0 and sx1 + o <= w)
        if best > 12:
            flags.append("menu bar status items changed")
    r["flags"], r["notes"] = flags, notes
    return r


def baseline_diff(r, img, base_dir, fname):
    p = os.path.join(base_dir, fname)
    if not os.path.exists(p):
        r["baseline"] = "missing"
        return
    b = Image.open(p).convert("RGB")
    if b.size != img.size:
        r["flags"].append(f"baseline is {b.size[0]}x{b.size[1]}, frame is {img.size[0]}x{img.size[1]}")
        return
    s = same_frame(b, img)
    r["baseline"] = round(s * 100, 2)
    if s > 0.02:
        r["flags"].append(f"differs from the baseline: {s * 100:.1f}% of the pixels")


# ---- collage

def font(size):
    for f in [os.environ.get("APPSWEEP_FONT", ""), "/run/current-system/sw/share/X11/fonts/DejaVuSans.ttf"]:
        if f and os.path.exists(f):
            return ImageFont.truetype(f, size)
    try:
        return ImageFont.truetype("DejaVuSans.ttf", size)
    except OSError:
        return ImageFont.load_default()


def collage(frames, out, per_page, flagged):
    cols = 3 if per_page == 9 else 4
    pages = []
    for p in range(0, len(frames), per_page):
        group = frames[p:p + per_page]
        tw, th = 640, None
        cells = []
        for path, label in group:
            im = Image.open(path).convert("RGB")
            th = round(im.height * tw / im.width)
            cells.append((im.resize((tw, th), Image.LANCZOS), label))
        pad, lab = 8, 30
        rows = (len(cells) + cols - 1) // cols
        page = Image.new("RGB", (cols * (tw + pad) + pad, rows * (th + lab + pad) + pad), "white")
        d, f = ImageDraw.Draw(page), font(17)
        for i, (im, label) in enumerate(cells):
            x, y = pad + (i % cols) * (tw + pad), pad + (i // cols) * (th + lab + pad)
            page.paste(im, (x, y))
            bad = label in flagged
            if bad:
                d.rectangle([x - 3, y - 3, x + tw + 2, y + th + 2], outline=(220, 40, 40), width=3)
            text = label + ("  [flagged]" if bad else "")
            tl = d.textlength(text, font=f)
            d.text((x + (tw - tl) / 2, y + th + 5), text, fill=(200, 30, 30) if bad else "black", font=f)
        name = os.path.join(out, f"collage-{len(pages) + 1}.png")
        page.save(name)
        pages.append(name)
    return pages


# ---- the sweep

def settle_desktop(s, need=20):
    """Wait for the desktop to stop changing: the Dock up, the menu bar drawn, two frames alike."""
    end = time.time() + 300
    while time.time() < end:
        if "yes" in s.run("pgrep -x Dock >/dev/null && pgrep -x MenuBar >/dev/null && echo yes", 10):
            break
        time.sleep(3)
    time.sleep(need)
    prev = None
    while time.time() < end:
        f = s.frame()
        if f is not None and prev is not None and same_frame(prev, f) < 0.001 and menubar_box(f):
            return f
        prev = f
        time.sleep(3)
    return prev


def sweep_app(s, i, path, desk, desk_dock, desk_bar):
    a = s.a
    name = name_of(path)
    label = f"{i:02d}-{name.replace(' ', '_')}"
    r = {"app": name, "path": path, "label": label, "timeout": a.timeout}
    before = s.crashes()
    stale = s.pids(path)
    s.kill(stale)
    log(label, "launching")
    t0 = time.time()
    r["open"] = s.run(s.gui(f"open -a '{path}'") + " 2>&1; echo \"rc=$?\"", 30).strip()[-400:]
    pid, img, prev, seen = None, None, None, False
    while time.time() - t0 < a.timeout:
        time.sleep(1)
        if pid is None:
            p = s.pids(path)
            pid = p[0] if p else None
        f = s.frame()
        if f is None:
            continue
        box, _ = window_box(desk, f, desk_dock)
        if box:
            seen = True
            # a window that stops changing for a second is drawn
            if prev is not None and same_frame(prev, f) < 0.002:
                img = f
                break
        prev = f
    r["window_seen"], r["launch_s"] = seen, round(time.time() - t0, 1)
    r["pid"] = pid
    if img is None:
        img = s.frame()
    time.sleep(a.settle)
    img = s.frame() or img
    fname = label + ".png"
    img.save(os.path.join(s.out, fname))
    r["screenshot"] = fname
    alive = bool(pid) and bool(s.pids(path))
    r["exited_early"] = pid is not None and not alive or (pid is None and not seen)
    # CPU over a window after settling, from the process's own CPU time
    if alive:
        c0, t = s.cpu_seconds(pid), time.time()
        time.sleep(a.cpu_window)
        c1 = s.cpu_seconds(pid)
        if c0 is not None and c1 is not None:
            r["cpu"] = round((c1 - c0) / (time.time() - t) * 100, 1)
            r["cpu_window"] = a.cpu_window
    # quit as a user would, then by PID
    r["quit"] = "exited"
    if alive:
        s.key("meta_l-q")
        r["quit"] = "cmd-q"
        end = time.time() + 8
        while time.time() < end and s.pids(path):
            time.sleep(1)
        left = s.pids(path)
        if left:
            s.kill(left)
            r["quit"] = "killed"
    time.sleep(1)
    after = s.crashes()
    exe = os.path.basename(path)[:-4]
    r["new_crashes"] = sorted(c for c in after - before)
    r["new_crashes_app"] = [c for c in r["new_crashes"] if exe.split()[0].lower() in c.lower()]
    # back to a clean desktop before the next one
    end, diff = time.time() + 15, 1.0
    while time.time() < end:
        f = s.frame()
        diff = same_frame(desk, f)
        if diff < 0.01:
            break
        time.sleep(1)
    r["leftover"] = round(diff * 100, 2) if diff >= 0.01 else 0
    check(r, desk, img, desk_dock, desk_bar)
    if a.baseline:
        baseline_diff(r, img, a.baseline, fname)
    return r, (os.path.join(s.out, fname), label)


def report(out, results, desk_info, a, pages):
    flagged = [r for r in results if r["flags"]]
    json.dump({"image": os.path.realpath(a.image), "size": a.size, "date": time.strftime("%Y-%m-%d %H:%M"),
               "apps": len(results), "flagged": [{"app": r["app"], "label": r["label"], "reasons": r["flags"],
                                                 "notes": r["notes"], "screenshot": r["screenshot"]} for r in flagged]},
              open(os.path.join(out, "report.json"), "w"), indent=1)
    json.dump({"desktop": desk_info, "apps": results}, open(os.path.join(out, "sweep.json"), "w"), indent=1, default=str)
    L = [f"# App sweep", "", f"Image `{os.path.realpath(a.image)}`, {a.size}, {time.strftime('%Y-%m-%d %H:%M')}. "
         f"{len(results)} apps, {len(flagged)} flagged.", ""]
    L += [f"Collage: " + ", ".join(f"[{os.path.basename(p)}]({os.path.basename(p)})" for p in pages), ""]
    for r in flagged:
        L.append(f"## {r['app']} ([{r['screenshot']}]({r['screenshot']}))")
        L += [f"- {f}" for f in r["flags"]]
        L += [f"- note: {n}" for n in r["notes"]]
        L.append("")
    if not flagged:
        L.append("Nothing flagged.")
    open(os.path.join(out, "report.md"), "w").write("\n".join(L) + "\n")
    return flagged


def main():
    p = argparse.ArgumentParser(description="Open every GUI app on a PureDarwin image, screenshot it and flag problems")
    p.add_argument("image")
    p.add_argument("outdir")
    p.add_argument("--size", default="1280x800", help="screen size, WIDTHxHEIGHT")
    p.add_argument("--baseline", help="a directory of frames from an earlier sweep to compare against")
    p.add_argument("--only", help="comma-separated app names")
    p.add_argument("--grid", type=int, choices=[9, 12], default=9)
    p.add_argument("--timeout", type=int, default=25, help="seconds to wait for an app's window")
    p.add_argument("--settle", type=float, default=3, help="seconds after the window appears before the shot")
    p.add_argument("--cpu-window", type=int, default=10)
    p.add_argument("--no-copy", action="store_true", help="run the overlay on the image itself, still read-only")
    p.add_argument("--keep-vm", action="store_true")
    p.add_argument("--overlay", action="append", default=[], help="a directory whose tree is copied over the guest's /")
    a = p.parse_args()
    if not re.match(r"^\d+x\d+$", a.size):
        p.error("--size wants WIDTHxHEIGHT")
    s = Sweep(a)
    # whatever ends the sweep, the VM goes with it
    atexit.register(s.stop)
    for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(sig, lambda n, f: sys.exit(128 + n))
    s.start()
    log("waiting for the desktop")
    # the startup Terminal is one of the apps, close it for a clean desktop
    if a.overlay:
        s.overlay(a.overlay)
    desk = settle_desktop(s)
    # it opens a little after the desktop, so close it once the desktop is up and settle again
    for _ in range(5):
        p = s.pids("/Applications/Utilities/Terminal.app")
        if not p:
            break
        s.kill(p)
        desk = settle_desktop(s, 5)
    if desk is None:
        raise SystemExit("appsweep: no desktop frame")
    if f"{desk.width}x{desk.height}" != a.size:
        log(f"the screen came up at {desk.width}x{desk.height}, not {a.size}")
    desk.save(os.path.join(s.out, "00-desktop.png"))
    desk_dock, desk_bar = dock_box(desk), menubar_box(desk)
    desk_info = {"dock": desk_dock, "menubar_h": desk_bar, "size": desk.size}
    log("desktop", desk_info)
    frames = [(os.path.join(s.out, "00-desktop.png"), "00-desktop")]
    results = []
    apps = s.apps()
    log(len(apps), "apps:", ", ".join(name_of(x) for x in apps))
    for i, path in enumerate(apps, 1):
        try:
            r, fr = sweep_app(s, i, path, desk, desk_dock, desk_bar)
        except Exception as e:
            # one app going wrong costs that app, not the sweep
            log(path, "failed:", repr(e))
            s.kill(s.pids(path))
            r = {"app": name_of(path), "path": path, "label": f"{i:02d}-{name_of(path)}", "flags": [f"sweep error: {e!r}"],
                 "notes": [], "screenshot": None}
            fr = None
        results.append(r)
        if fr:
            frames.append(fr)
        log(r["label"], "flags:", r["flags"] or "none")
    # crash reports for the apps, kept with the frames
    rep = s.run(f"find {CRASH_DIRS} -type f 2>/dev/null | while read f; do echo \"=== $f\"; head -c 20000 \"$f\"; done; true", 120)
    if rep.strip():
        open(os.path.join(s.out, "crashes.txt"), "w").write(rep)
    flagged_labels = {r["label"] for r in results if r["flags"]}
    pages = collage(frames, s.out, a.grid, flagged_labels)
    flagged = report(s.out, results, desk_info, a, pages)
    s.stop()
    print(f"{len(results)} apps, {len(flagged)} flagged, report in {os.path.join(s.out, 'report.md')}")
    for r in flagged:
        print(f"  {r['app']}: " + "; ".join(r["flags"]))


if __name__ == "__main__":
    main()
