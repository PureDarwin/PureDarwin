# pd-selftest.py - test the machine PureDarwin runs on: system checks, then every installed GUI app in turn
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# pd-selftest [--out DIR] [--only A,B] [--no-apps] [--apps-dir DIR] [--fetch NAME,...|all] [--settle S]
#             [--tester NAME] [--online]
#
# Runs on PureDarwin itself, as the desktop's user. The app runs are compat.py's (run_app, classify, parse_log,
# window_check) on compat.Local, which runs the commands here instead of in a VM, and the app list and crash
# report helpers are appsweep.py's. The report directory gets results.json (the system checks and every app's
# result as a compat record), db/apps/... (the same records laid out as a compat database, ready to merge),
# summary.txt, screenshots and logs, and a .tar.gz of it all next to it for sending back.
import argparse, datetime, json, os, plistlib, re, shutil, socket, subprocess, sys, tarfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
for d in (os.environ.get("PD_COMPAT_DIR", ""), os.path.join(HERE, "..", "compat"), os.path.join(HERE, "..", "appsweep")):
    if d and os.path.isdir(d):
        sys.path.insert(0, d)
import compat, compatdb, appsweep
from compat import GUI_ENV

SCHEMA = "puredarwin-selftest/1"
BACKEND = "pd-hw"
GOOD_APP = ("ok", "works", "launches")
WARN_APP = ("no-window", "hang", "skipped")


def sh(cmd, timeout=30):
    """A command's output, empty when it fails or does not exist."""
    try:
        r = subprocess.run(cmd, shell=isinstance(cmd, str), capture_output=True, text=True, timeout=timeout,
                           stdin=subprocess.DEVNULL, errors="replace")
        return r.stdout
    except (OSError, subprocess.TimeoutExpired):
        return ""


def sysctl(name):
    return sh(["sysctl", "-n", name]).strip()


def ioreg(cls):
    """Every object of class cls in the registry, as plists, [] when ioreg cannot say."""
    out = sh(["ioreg", "-a", "-r", "-d1", "-c", cls], 60)
    try:
        return plistlib.loads(out.encode()) if out.strip() else []
    except Exception:
        return []


def read(path, tail=200000):
    try:
        with open(path, "rb") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - tail))
            return f.read().decode(errors="replace")
    except OSError:
        return ""


# ---- system checks: each gives (status, detail, data), status PASS, WARN, FAIL or INFO

def check_os():
    try:
        v = plistlib.load(open("/System/Library/CoreServices/SystemVersion.plist", "rb"))
    except (OSError, ValueError):
        v = {}
    u = os.uname()
    d = {"product": v.get("ProductName", ""), "release": v.get("ProductUserVisibleVersion", ""),
         "version": v.get("ProductVersion", ""), "build": v.get("ProductBuildVersion", ""),
         "kernel": u.release, "kernel_version": u.version, "arch": u.machine}
    ok = u.sysname == "Darwin" and d["product"]
    return ("PASS" if ok else "FAIL"), f"{d['product']} {d['release']} ({d['version']} {d['build']}), Darwin {u.release} {u.machine}", d


def check_cpu():
    n = sysctl("hw.ncpu")
    brand = sysctl("machdep.cpu.brand_string") or sysctl("hw.model") or "unknown CPU"
    d = {"ncpu": int(n) if n.isdigit() else None, "brand": brand.strip(), "model": sysctl("hw.model").strip(),
         "cpufamily": sysctl("hw.cpufamily")}
    return ("PASS" if d["ncpu"] else "FAIL"), f"{d['ncpu']} CPUs, {d['brand']}", d


def check_memory():
    m = sysctl("hw.memsize")
    total = int(m) if m.isdigit() else 0
    free = None
    vs = sh(["vm_stat"])
    pg = re.search(r"page size of (\d+)", vs)
    fp = re.search(r"Pages free:\s+(\d+)", vs)
    if pg and fp:
        free = int(pg.group(1)) * int(fp.group(1))
    d = {"total_bytes": total, "free_bytes": free}
    st = "FAIL" if not total else ("WARN" if total < 2 << 30 else "PASS")
    return st, f"{total / 2**30:.1f} GiB" + (f", {free / 2**30:.1f} GiB free" if free is not None else ""), d


def compositor_lines():
    logs = ["/var/log/argon.log", "/var/log/neuswc.log"]
    # an image can send neuswc's output to its own log, argon-session reads NEUSWC_LOG from /etc/neuswc.env
    m = re.search(r"NEUSWC_LOG=\"?([^\"\s]+)", read("/etc/neuswc.env"))
    if m:
        logs.append(m.group(1))
    lines = []
    for p in dict.fromkeys(logs):
        lines += [l.strip() for l in read(p).splitlines() if l.startswith("neuswc: ")]
    return lines


def check_gpu():
    gpus = []
    for dev in ioreg("IOPCIDevice"):
        cc = dev.get("class-code")
        if isinstance(cc, bytes) and len(cc) >= 4 and cc[2] == 0x03:
            vid, did = dev.get("vendor-id", b"\0\0"), dev.get("device-id", b"\0\0")
            gpus.append("%s %04x:%04x" % (dev.get("IOName", "?"), int.from_bytes(vid[:2], "little"), int.from_bytes(did[:2], "little")))
    dri = sorted(os.listdir("/dev/dri")) if os.path.isdir("/dev/dri") else []
    # the renderer line, not the last one: GL is followed by "compositing straight into the display's flip pair"
    comp = [l for l in compositor_lines() if "compositing with GL on" in l or "on the CPU" in l]
    mode = comp[-1] if comp else ""
    d = {"pci_display": gpus, "dri": dri, "compositor": mode}
    # arm64 GPUs such as the X13s's Adreno are platform devices, so no PCI display device is normal there
    where = (", ".join(gpus) or "no PCI display device") + (f", /dev/dri: {' '.join(dri)}" if dri else ", no /dev/dri")
    if "compositing with GL on" in mode:
        return "PASS", f"{where}. {mode}", d
    if "on the CPU" in mode:
        return "WARN", f"{where}. {mode}", d
    # no line is missing evidence, not a failed GPU
    return "INFO", f"{where}. could not tell GL from CPU compositing, no compositor line in the logs", d


def running():
    """Names of the running processes. pgrep does not see other users' processes here, ps shows them as (name)."""
    names = set()
    for l in sh(["ps", "-axo", "comm="]).splitlines():
        l = l.strip()
        names.add(os.path.basename(l[1:-1] if l.startswith("(") and l.endswith(")") else l))
    return names


def check_desktop():
    procs = running()
    up = {p: p in procs for p in ("neuswc", "Dock", "MenuBar")}
    d = {"running": up}
    missing = [p for p, v in up.items() if not v]
    return ("PASS" if not missing else "FAIL"), ("neuswc, Dock and MenuBar running" if not missing else "not running: " + ", ".join(missing)), d


# AppKit test programs shipped beside pd-selftest, each prints "ok"/"FAIL" lines and "NAME: N failures"
APPKIT_TESTS = "/usr/libexec/pd-selftest"


def check_appkit(local):
    """The AppKit tests on the desktop: NSAlert's buttons, accessory fields, keys and sheets (nsalert)."""
    names = sorted(n for n in os.listdir(APPKIT_TESTS) if os.access(os.path.join(APPKIT_TESTS, n), os.X_OK)) \
        if os.path.isdir(APPKIT_TESTS) else []
    if not names:
        return "WARN", f"no AppKit tests in {APPKIT_TESTS}", {}
    d, bad = {}, []
    for n in names:
        log, rc = os.path.join(local.work, n + ".log"), os.path.join(local.work, n + ".rc")
        for f in (log, rc):
            if os.path.exists(f):
                os.remove(f)
        # in the desktop's session like an app, the exit status through a file: bsexec does not pass it on
        local.run(f"{compat.GUI_LAUNCH} env {GUI_ENV} sh -c '{APPKIT_TESTS}/{n} > {log} 2>&1; echo $? > {rc}'", 180)
        out = read(log)
        code = read(rc).strip()
        fails = [l for l in out.splitlines() if l.startswith("FAIL")]
        summary = re.search(rf"^{re.escape(n)}: (\d+) failures", out, re.M)
        d[n] = {"exit": code, "failures": fails[:20], "summary": summary.group(0) if summary else None}
        if code != "0" or summary is None or fails:
            bad.append(f"{n} exit {code or 'none'}" + (f", {fails[0]}" if fails else ""))
    if bad:
        return "FAIL", "; ".join(bad)[:300], d
    return "PASS", ", ".join(names) + " passed", d


def check_network(online):
    ifs = {}
    for l in sh(["netstat", "-in"]).splitlines()[1:]:
        f = l.split()
        if len(f) < 4:
            continue
        name = f[0].rstrip("*")
        if name.startswith(("lo", "gif", "stf", "utun", "anpi")):
            continue
        e = ifs.setdefault(name, {"up": not f[0].endswith("*"), "mac": "", "ipv4": ""})
        if f[2].startswith("<Link"):
            e["mac"] = f[3] if re.match(r"^[0-9a-f]{1,2}(:[0-9a-f]{1,2}){5}$", f[3]) else ""
    for n, e in ifs.items():
        e["ipv4"] = sh(["ipconfig", "getifaddr", n], 10).strip()
    route = re.search(r"^default\s+(\S+)\s+\S+\s+(\S+)", sh(["netstat", "-rn", "-f", "inet"]), re.M)
    d = {"interfaces": ifs, "default_route": route.group(1) if route else None, "default_if": route.group(2) if route else None}
    if online:
        code = sh(["curl", "-s", "-o", "/dev/null", "-m", "20", "-w", "%{http_code}", "https://github.com/"], 30).strip()
        d["online_http_code"] = code
    names = ", ".join(f"{n} {e['ipv4'] or 'no address'}" for n, e in ifs.items()) or "no interfaces"
    have = [n for n, e in ifs.items() if e["ipv4"]]
    st = "PASS" if have and route else ("WARN" if ifs else "FAIL")
    if online and d.get("online_http_code", "")[:1] not in ("2", "3"):
        st = "FAIL"
    txt = names + (f", default route via {d['default_route']}" if route else ", no default route")
    if online:
        txt += f", https://github.com/ answered {d['online_http_code'] or 'nothing'}"
    return st, txt, d


def check_audio():
    engines = [e.get("IOName") or e.get("IORegistryEntryName") or "?" for e in ioreg("IOAudioEngine")]
    log = read("/var/log/coreaudiod.log")
    reg = re.findall(r"coreaudiod: registered (.+)", log)
    waiting = "no IOAudioEngine yet" in log
    d = {"io_audio_engines": engines, "coreaudiod_registered": sorted(set(reg)), "coreaudiod_waiting": waiting and not reg,
         "coreaudiod_running": "coreaudiod" in running()}
    if engines or reg:
        return "PASS", f"{len(engines)} IOAudioEngine, coreaudiod registered: {', '.join(sorted(set(reg))) or 'none'}", d
    return "WARN", "no audio device (no IOAudioEngine" + (", coreaudiod is waiting for one)" if waiting else ")"), d


def check_disk():
    st = os.statvfs("/")
    free, total = st.f_bavail * st.f_frsize, st.f_blocks * st.f_frsize
    dev = ""
    for l in sh(["df", "-k", "/"]).splitlines()[1:]:
        dev = l.split()[0]
    d = {"root_device": dev, "total_bytes": total, "free_bytes": free}
    s = "FAIL" if free < 256 << 20 else ("WARN" if free < 1 << 30 else "PASS")
    return s, f"/ on {dev}: {free / 2**30:.1f} GiB free of {total / 2**30:.1f} GiB", d


def check_boot():
    m = re.search(r"sec = (\d+)", sysctl("kern.boottime"))
    boot = int(m.group(1)) if m else None
    d = {"boottime": boot, "uptime_s": int(time.time() - boot) if boot else None, "desktop_after_s": None}
    # the Dock is the last thing the desktop starts, its start time against the kernel's boot time
    pid = sh(["pgrep", "-x", "Dock"]).split()
    if boot and pid:
        et = sh(["ps", "-o", "etime=", "-p", pid[0]]).strip()
        m = re.match(r"(?:(\d+)-)?(?:(\d+):)?(\d+):(\d+)$", et)
        if m:
            dd, hh, mm, ss = (int(x or 0) for x in m.groups())
            started = time.time() - (dd * 86400 + hh * 3600 + mm * 60 + ss)
            d["desktop_after_s"] = int(started - boot)
    if not boot:
        return "FAIL", "kern.boottime unreadable", d
    txt = f"up {d['uptime_s'] // 60} min"
    if d["desktop_after_s"] is not None:
        txt += f", desktop (Dock) started {d['desktop_after_s']} s after kern.boottime"
    return "INFO", txt, d


def check_crashes(sweep):
    found = sorted(sweep.crashes())
    d = {"reports": found}
    return ("PASS" if not found else "WARN"), (f"{len(found)} crash reports: " + ", ".join(found[:8]) + (" ..." if len(found) > 8 else "")) if found else "no crash reports", d


def check_launchd():
    out = sh("sudo -n launchctl list 2>/dev/null || launchctl list", 30)
    bad = []
    for l in out.splitlines()[1:]:
        f = l.split(None, 2)
        if len(f) == 3 and f[1] not in ("0", "-") and re.match(r"^-?\d+$", f[1]):
            bad.append({"label": f[2], "status": int(f[1])})
    d = {"failed": bad, "domain": "system" if sh("sudo -n true && echo y").strip() == "y" else "user"}
    if not out.strip():
        return "WARN", "launchctl list gave nothing", d
    return ("PASS" if not bad else "WARN"), (", ".join(f"{b['label']} ({b['status']})" for b in bad) or "no service exited with an error") + f" [{d['domain']} domain]", d


def check_sshd():
    plist = "/System/Library/LaunchDaemons/org.puredarwin.sshd.plist"
    d = {"installed": os.path.exists("/sbin/sshd"), "job": os.path.exists(plist),
         "running": "sshd" in running()}
    d["listening"] = bool(re.search(r"[.:]22\s.*LISTEN", sh(["netstat", "-an", "-p", "tcp"])))
    if not d["installed"] and not d["job"]:
        return "FAIL", "no sshd on this image (/sbin/sshd and its launchd job missing)", d
    if d["running"] and d["listening"]:
        return "PASS", "sshd running, listening on port 22", d
    missing = [k for k in ("installed", "job", "running", "listening") if not d[k]]
    return "FAIL", "sshd not " + ", not ".join(missing), d


# ---- apps

def ancestors():
    """Command lines of this process and its parents, so the Terminal running the test is not killed by it."""
    cmds, pid = [], os.getpid()
    for _ in range(32):
        out = sh(["ps", "-o", "ppid=,command=", "-p", str(pid)]).strip()
        if not out:
            break
        ppid, _, cmd = out.partition(" ")
        cmds.append(cmd)
        if not ppid.strip().isdigit() or int(ppid) <= 1:
            break
        pid = int(ppid)
    return cmds


def app_version(bundle):
    try:
        with open(os.path.join(bundle, "Contents/Info.plist"), "rb") as f:
            return str(plistlib.load(f).get("CFBundleShortVersionString", ""))
    except Exception:
        return ""


COMPAT_EXTRACT = compat.extract


# notes on unpacked dmgs by the directory they went to, such as an image that would not detach
DMG_NOTES = {}


def dmg_mounts(disks):
    """Mount points of the attached disks' volumes, from mount(8): "/dev/disk1s1 on /Volumes/X (hfs, ...)"."""
    out = []
    for l in sh(["mount"]).splitlines():
        m = re.match(r"^(/dev/disk\d+)(s\d+)? on (.+) \([^()]*\)$", l)
        if m and m.group(1) in disks:
            out.append(m.group(3))
    return out


class DmgError(Exception):
    """A disk image that would not attach or held no app, recorded as install-failed."""


def is_dmg(path):
    try:
        with open(path, "rb") as f:
            f.seek(max(os.path.getsize(path) - 512, 0))
            return f.read(4) == b"koly"
    except OSError:
        return False


def dmg_extract(path, dest):
    """A dmg through PureDarwin's own stack: hdiutil attaches it read-only through diskimagesd, the app is copied
    out, and the image is detached again whatever happened. The host path keeps 7z."""
    hd = shutil.which("hdiutil")
    if not hd:
        raise DmgError("dmg: no hdiutil on this image")
    mnt = os.path.join(dest, ".mnt")
    os.makedirs(mnt, exist_ok=True)
    r = subprocess.run([hd, "attach", "-readonly", "-nobrowse", "-mountpoint", mnt, path], capture_output=True,
                       text=True, errors="replace", stdin=subprocess.DEVNULL, timeout=300)
    # each disk it attached is a line "/dev/diskN<TAB>content<TAB>mount point", the mount point empty when not mounted
    rows = [l.split("\t") for l in r.stdout.splitlines() if l.startswith("/dev/")]
    disks = sorted({re.sub(r"s\d+$", "", x[0].strip()) for x in rows})
    mounts = [x[2].strip() for x in rows if len(x) > 2 and x[2].strip()]
    # diskarbitrationd can mount the volume itself under /Volumes first, then hdiutil prints no mount point
    for _ in range(20):
        if mounts or r.returncode or not disks:
            break
        time.sleep(0.5)
        mounts = dmg_mounts(disks)
    try:
        if r.returncode or not mounts:
            raise DmgError("dmg: would not attach: " + ((r.stderr or r.stdout).strip() or "no volume mounted")[-300:])
        for m in mounts:
            for dp, ds, _ in os.walk(m):
                for x in sorted(ds):
                    if x.endswith(".app"):
                        shutil.copytree(os.path.join(dp, x), os.path.join(dest, x), symlinks=True)
                ds[:] = [x for x in ds if not x.endswith(".app")]
    finally:
        left = []
        for dk in disks:
            d = subprocess.run([hd, "detach", "-force", dk], capture_output=True, text=True, errors="replace",
                               stdin=subprocess.DEVNULL, timeout=120)
            if d.returncode:
                left.append(f"{dk} ({(d.stderr or d.stdout).strip()[-120:]})")
        if left:
            DMG_NOTES[dest] = "dmg left attached: " + ", ".join(left)
        try:
            os.rmdir(mnt)
        except OSError:
            pass


def extract(path, dest):
    """compat.extract, with dmg files attached with hdiutil instead of unpacked with 7z."""
    if is_dmg(path):
        os.makedirs(dest, exist_ok=True)
        return dmg_extract(path, dest)
    return COMPAT_EXTRACT(path, dest)


def folder_apps(d, cache):
    """.app bundles in d, and archives in d unpacked with extract (zip, tar and dmg)."""
    out = []
    for f in sorted(os.listdir(d)):
        p = os.path.join(d, f)
        if f.endswith(".app") and os.path.isdir(p):
            out.append(({"name": f[:-4], "bundle": f}, p, None))
        elif os.path.isfile(p):
            dest = os.path.join(cache, re.sub(r"[^A-Za-z0-9._-]", "_", f))
            app = {"name": re.sub(r"\.(zip|dmg|pkg|tar(\.[a-z0-9]+)?|tgz)$", "", f, flags=re.I), "url": "file://" + p}
            try:
                extract(p, dest)
                b = next((os.path.join(dp, x) for dp, ds, _ in os.walk(dest) for x in sorted(ds) if x.endswith(".app")), None)
                out.append((app, b, None if b else "no .app in the archive"))
            except DmgError as e:
                out.append((app, None, str(e)))
            except Exception as e:
                out.append((app, None, f"could not unpack: {e}"[:300]))
    return out


def main():
    ap = argparse.ArgumentParser(description="Test this PureDarwin machine: system checks and app launches, one report to send back")
    ap.add_argument("--out", help="report directory, default ~/pd-selftest-HOST-STAMP")
    ap.add_argument("--only", default="", help="comma-separated app names")
    ap.add_argument("--no-apps", action="store_true", help="system checks only")
    ap.add_argument("--apps-dir", help="also test the .app bundles and zip/tar archives in this folder")
    ap.add_argument("--fetch", default="", help="also download these apps.json apps (comma-separated or all), needs network")
    ap.add_argument("--apps", default=os.path.join(os.path.dirname(compat.__file__), "apps.json"))
    ap.add_argument("--settle", type=int, default=20, help="seconds an app gets before its screenshot")
    ap.add_argument("--tester", default="", help="your name, recorded as reported_by")
    ap.add_argument("--online", action="store_true", help="also check that https://github.com/ answers")
    a = ap.parse_args()

    if os.uname().sysname != "Darwin":
        sys.exit("pd-selftest: runs on PureDarwin itself, use compat.py or appsweep.py from a host")
    # the image's Python looks for CA certificates in its build's store path, the system's are in /etc/ssl
    if os.path.exists("/etc/ssl/cert.pem"):
        os.environ.setdefault("SSL_CERT_FILE", "/etc/ssl/cert.pem")
    # compat.fetch calls compat.extract, on the device that is the dmg-aware one (only in this process)
    compat.extract = extract
    host = socket.gethostname().split(".")[0] or "puredarwin"
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    out = os.path.abspath(a.out or os.path.expanduser(f"~/pd-selftest-{host}-{stamp}"))
    os.makedirs(out, exist_ok=True)
    work = os.path.join(out, ".work")
    local = compat.Local(work)
    # appsweep's guest helpers (app list, crash reports, PIDs) on the local backend
    sweep = appsweep.Sweep.__new__(appsweep.Sweep)
    sweep.a, sweep.vm = argparse.Namespace(only=a.only), local

    print(f"pd-selftest: report in {out}", flush=True)
    checks = []

    def record(name, fn, *args):
        try:
            st, txt, data = fn(*args)
        except Exception as e:
            st, txt, data = "FAIL", f"check failed: {e!r}"[:300], {}
        checks.append({"check": name, "status": st, "detail": txt, "data": data})
        print(f"[{st:4}] {name:10} {txt}", flush=True)

    record("os", check_os)
    record("cpu", check_cpu)
    record("memory", check_memory)
    record("gpu", check_gpu)
    record("desktop", check_desktop)
    record("appkit", check_appkit, local)
    record("network", check_network, a.online)
    record("audio", check_audio)
    record("disk", check_disk)
    record("boot", check_boot)
    record("crashes", check_crashes, sweep)
    record("launchd", check_launchd)
    record("sshd", check_sshd)

    base = local.screendump(os.path.join(work, "base.ppm"))
    if base:
        compat.write_png(base, os.path.join(out, "desktop.png"))
        record("screenshot", lambda: ("PASS", f"swcsnap {base[0]}x{base[1]}, desktop.png", {"size": base[:2]}))
    else:
        why = "no swcsnap" if not shutil.which("swcsnap") else "swcsnap gave no frame"
        record("screenshot", lambda: ("WARN", f"unavailable ({why}), apps are judged without screenshots", {}))

    osd = checks[0]["data"]
    backend = {"kind": BACKEND, "puredarwin_commit": "unknown", "commit_date": "", "release": osd.get("release", ""),
               "build": osd.get("build", ""), "arch": osd.get("arch", ""), "machine": checks[1]["data"].get("model", ""),
               "host": host}
    if a.tester:
        backend["reported_by"] = a.tester

    tests = []
    if not a.no_apps:
        # hidden bundles (.PDAppInstall) are helpers another app starts, not apps of their own
        for p in [p for p in sweep.apps() if not os.path.basename(p).startswith(".")]:
            tests.append(({"name": appsweep.name_of(p)}, p, None))
        if a.apps_dir:
            for app, b, err in folder_apps(a.apps_dir, os.path.join(work, "apps")):
                tests.append((app, b, err))
        if a.fetch:
            known = json.load(open(a.apps))["apps"]
            want = None if a.fetch == "all" else set(a.fetch.split(","))
            for app in known:
                if app.get("manual") or app.get("build") == "source" or (want is not None and app["name"] not in want):
                    continue
                print(f"pd-selftest: fetching {app['name']}", flush=True)
                try:
                    tests.append((app, compat.fetch(app, os.path.join(work, "fetch")), None))
                except DmgError as e:
                    tests.append((app, None, str(e)))
                except Exception as e:
                    tests.append((app, None, f"fetch: {e}"[:300]))

    mine = ancestors()
    results, records = [], []
    run = stamp
    date = compatdb.now()
    for app, bundle, err in tests:
        n = app["name"]
        r = {"name": n, "toolkit": app.get("toolkit", ""), "status": "skipped"}
        if err or not bundle:
            r.update(status="install-failed" if (err or "").startswith("dmg:") else "fetch-failed", error=err or "no bundle")
        elif any(bundle.rstrip("/") + "/" in c for c in mine):
            r.update(status="skipped", error="this app is running pd-selftest, it is not killed by its own test")
        else:
            try:
                app["_exe"] = os.path.basename(compat.executable(bundle, app))
                app["_version"] = app_version(bundle) or app.get("_version", "")
                before = sweep.crashes()
                r.update(compat.run_app(local, app, bundle, out, base, a.settle, remove=False))
                new = sorted(sweep.crashes() - before)
                if new:
                    r["new_crashes"] = new
                    r["error"] = "crash reports: " + ", ".join(new)
            except Exception as e:
                r.update(status="skipped", error=f"run failed: {e!r}"[:300])
        for d, note in DMG_NOTES.items():
            if bundle and bundle.startswith(d + "/"):
                r["error"] = (r.get("error", "") + ", " if r.get("error") else "") + note
        results.append(r)
        rec = compat.to_record(app, r, backend, run, date)
        shot = os.path.join(out, r["screenshot"]) if r.get("screenshot") else None
        lg = os.path.join(out, n + ".log")
        compatdb.write(os.path.join(out, "db"), rec, shot, lg if os.path.exists(lg) else None)
        records.append(rec)
        st = "PASS" if r["status"] in GOOD_APP else ("WARN" if r["status"] in WARN_APP else "FAIL")
        extra = r.get("first_dyld") or r.get("error") or ""
        if r.get("changed") is not None:
            extra = f"screen changed {r['changed']}%" + (f", {extra}" if extra else "")
        print(f"[{st:4}] app        {n}: {r['status']}" + (f" ({extra[:160]})" if extra else ""), flush=True)

    # the summary
    nfail = sum(1 for c in checks if c["status"] == "FAIL")
    nwarn = sum(1 for c in checks if c["status"] == "WARN")
    good = sum(1 for r in results if r["status"] in GOOD_APP)
    lines = [f"pd-selftest {stamp} on {host}", f"{osd.get('product', '')} {osd.get('release', '')} ({osd.get('build', '')}), {osd.get('arch', '')}, {backend['machine']}", ""]
    lines += [f"[{c['status']:4}] {c['check']:10} {c['detail']}" for c in checks]
    lines.append("")
    for r in results:
        lines.append(f"app {r['name']}: {r['status']}" + (f" - {r.get('first_dyld') or r.get('error')}" if (r.get('first_dyld') or r.get('error')) else "")
                     + (f" (screen changed {r['changed']}%)" if r.get("changed") is not None else ""))
    lines += ["", f"system: {len(checks) - nfail - nwarn} pass, {nwarn} warn, {nfail} fail. apps: {good} of {len(results)} launch or run cleanly."]
    txt = "\n".join(lines) + "\n"
    open(os.path.join(out, "summary.txt"), "w").write(txt)
    me = os.path.realpath(__file__)
    json.dump({"schema": SCHEMA, "run": run, "date": date, "host": host, "backend": backend,
               "selftest": {"path": me, "compat": os.path.realpath(compat.__file__)},
               "system": checks, "results": records}, open(os.path.join(out, "results.json"), "w"), indent=1, default=str)
    shutil.rmtree(work, ignore_errors=True)
    tgz = out.rstrip("/") + ".tar.gz"
    with tarfile.open(tgz, "w:gz") as t:
        t.add(out, arcname=os.path.basename(out))
    print("", flush=True)
    print(lines[-1])
    print(f"pd-selftest: report {out}, send {tgz}")
    sys.exit(1 if nfail or any(r["status"] not in GOOD_APP + WARN_APP for r in results) else 0)


if __name__ == "__main__":
    main()
