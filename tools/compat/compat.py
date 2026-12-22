# compat.py - fetch macOS apps, check their imports against PureDarwin, run each in a PD VM and report
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# compat.py --systree TREE [--image IMG] [--pdlinux OUT --pdlinux-root TREE] [--db DIR] [--apps apps.json] [--only a,b]
#           [--static-only] [--out DIR] [--publish DIR]
# compat.py --record NAME --db DIR --backend pdlinux --status S [--screenshot PNG] [--log LOG] [--notes TEXT]
# Tools it wants on PATH: qemu-system-x86_64, qemu-img, llvm-nm, llvm-objdump, 7z, curl, tar, unzip, and for pdlinux
# Xvfb, xwd and magick.
import argparse, datetime, functools, html, http.server, json, os, plistlib, re, shutil, socket, socketserver
import struct, subprocess, sys, threading, time, urllib.parse, urllib.request, zlib
import compatdb

HERE = os.path.dirname(os.path.abspath(__file__))
# the console belongs to the desktop's startup account: the display is loginwindow's socket, lent to it
GUI_ENV = "WAYLAND_DISPLAY=/var/run/user/0/wayland-0 XDG_RUNTIME_DIR=/var/run/user/$(id -u)"
# apps start in the desktop's bootstrap session, as the Dock starts them, so they reach the menu bar and other agents
GUI_LAUNCH = "launchctl bsexec $(pgrep -x MenuBar | head -1)"
# a known first password for test runs, loginwindow takes it from this boot-arg and skips its first-boot prompt
TEST_BOOT_ARGS = "pd_test_password=compat"
# 7-Zip itself reads the lzfse and lzma dmgs that p7zip cannot, p7zip is the fallback
SEVENZ = shutil.which("7zz") or "7z"
RANK = {"ok": 0, "works": 0, "launches": 0, "no-window": 1, "hang": 1, "exited": 2, "exception": 3, "crashed": 3,
        "dyld-error": 4, "install-failed": 5, "fetch-failed": 6, "skipped": 7}


def log(*a):
    print("compat:", *a, file=sys.stderr, flush=True)


def sh(*a, **k):
    return subprocess.run(a, capture_output=True, text=True, **k)


# ---- fetching

def resolve_url(app):
    """The download URL and the version it is, the release tag or a version found in the file name."""
    if "url" in app:
        m = re.search(r"[-_]v?([0-9]+(?:\.[0-9]+)+)", app["url"].rsplit("/", 1)[-1])
        return app["url"], app.get("version") or (m.group(1) if m else "")
    req = urllib.request.Request(f"https://api.github.com/repos/{app['github']}/releases/latest",
                                 headers={"User-Agent": "pd-compat", "Accept": "application/vnd.github+json"})
    rel = json.load(urllib.request.urlopen(req, timeout=60))
    for a in rel["assets"]:
        if re.search(app["asset"], a["name"]):
            return a["browser_download_url"], rel.get("tag_name", "")
    raise RuntimeError(f"no asset matching {app['asset']} in {rel.get('tag_name')}")


def restore_symlinks(root):
    """7z writes an HFS+ symlink as a small regular file holding the link target. Turn those back into symlinks
    where the text names an existing sibling, so Versions/Current and libfoo.6.dylib resolve again."""
    for dp, ds, fs in os.walk(root):
        for f in fs:
            p = os.path.join(dp, f)
            try:
                if os.path.islink(p) or os.path.getsize(p) > 255:
                    continue
                t = open(p, "rb").read()
            except OSError:
                continue
            if not t or b"\n" in t or b"\0" in t or t.startswith(b"/"):
                continue
            try:
                target = t.decode()
            except UnicodeDecodeError:
                continue
            if target != f and os.path.exists(os.path.join(dp, target)):
                os.remove(p)
                os.symlink(target, p)


def extract(path, dest):
    """Unpack whatever the download is into dest: zip, tarballs, dmg, pkg (xar with cpio payloads), or a bare binary."""
    os.makedirs(dest, exist_ok=True)
    head = open(path, "rb").read(8)
    n = path.lower()
    with open(path, "rb") as f:
        f.seek(max(os.path.getsize(path) - 512, 0))
        dmg = f.read(4) == b"koly"
    if dmg:
        # dmg: 7z reads HFS+ and APFS images, the partition comes out as a second layer on older dmgs
        sh(SEVENZ, "x", "-y", f"-o{dest}", path)
        for f in os.listdir(dest):
            if f.endswith((".hfs", ".hfsx", ".apfs", ".img")):
                sh(SEVENZ, "x", "-y", f"-o{dest}", os.path.join(dest, f))
                os.remove(os.path.join(dest, f))
        restore_symlinks(dest)
    elif head[:4] in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe"):
        shutil.copy(path, dest)
        os.chmod(os.path.join(dest, os.path.basename(path)), 0o755)
    elif head[:2] == b"PK":
        sh("unzip", "-q", "-o", path, "-d", dest)
    elif head[:4] == b"xar!":
        sh(SEVENZ, "x", "-y", f"-o{dest}/pkg", path)
        # 7z hands payloads back as gzip'd or already plain cpio, as Payload or Payload~
        for dp, _, fs in os.walk(f"{dest}/pkg"):
            for f in fs:
                if f.startswith("Payload"):
                    pl = os.path.join(dp, f)
                    cat = "gzip -dc" if open(pl, "rb").read(2) == b"\x1f\x8b" else "cat"
                    subprocess.run(["sh", "-c", f'{cat} "$0" | (cd "$1" && cpio -idm --quiet)', pl, dest])
        shutil.rmtree(f"{dest}/pkg")
    elif n.endswith((".tar.gz", ".tgz", ".tbz", ".tar.bz2", ".tar.xz", ".tar")) or head[:2] in (b"\x1f\x8b", b"BZ"):
        sh("tar", "-xf", path, "-C", dest)
    else:
        sh(SEVENZ, "x", "-y", f"-o{dest}", path)


def find_bundle(root, app):
    want = app.get("bundle") or app.get("exe")
    for dp, ds, fs in os.walk(root):
        ds.sort()
        if want in ds or want in fs:
            return os.path.join(dp, want)
    return None


def build_source(app, cache, flake):
    """A source entry: build its nix attr from the PureDarwin flake, the app is the given path in the output."""
    src = app["source"]
    if "nix" not in src:
        raise RuntimeError("source entries need a nix attr, recipes are run by hand")
    d = os.path.join(cache, app["name"])
    os.makedirs(d, exist_ok=True)
    out = os.path.join(d, "out")
    r = sh("nix", "build", f"{flake}#{src['nix']}", "--max-jobs", "2", "-o", out)
    if r.returncode:
        raise RuntimeError(f"nix build {src['nix']} failed: {r.stderr.strip()[-300:]}")
    app["_version"] = src.get("version", "")
    app["_url"] = src["nix"]
    b = os.path.join(out, src["path"])
    if not os.path.exists(b):
        raise RuntimeError(f"{src['path']} not in the build output")
    return b


def fetch(app, cache, flake="."):
    if app.get("build") == "source":
        return build_source(app, cache, flake)
    d = os.path.join(cache, app["name"])
    got = os.path.join(d, "x")
    vf = os.path.join(d, "version")
    if os.path.isdir(got):
        b = find_bundle(got, app)
        if b:
            app["_version"] = open(vf).read().strip() if os.path.exists(vf) else ""
            return b
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    url, app["_version"] = resolve_url(app)
    app["_url"] = url
    open(vf, "w").write(app["_version"] + "\n")
    dl = os.path.join(d, re.sub(r"[^A-Za-z0-9._-]", "_", url.rsplit("/", 1)[-1]) or "download")
    log(app["name"], "fetching", url)
    r = sh("curl", "-fsSL", "--retry", "2", "-o", dl, url)
    if r.returncode:
        raise RuntimeError(f"download failed: {r.stderr.strip()[:200]}")
    extract(dl, got)
    os.remove(dl)
    b = find_bundle(got, app)
    if not b:
        raise RuntimeError(f"{app.get('bundle') or app.get('exe')} not found in the download")
    return b


def executable(bundle, app):
    if app.get("cli"):
        return bundle
    with open(os.path.join(bundle, "Contents/Info.plist"), "rb") as f:
        exe = plistlib.load(f)["CFBundleExecutable"]
    return os.path.join(bundle, "Contents/MacOS", exe)


# ---- static check

def is_macho(p):
    try:
        with open(p, "rb") as f:
            m = f.read(4)
    except OSError:
        return False
    return m in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe")


@functools.lru_cache(maxsize=None)
def lib_exports(path, root):
    # a re-exported symbol prints as "I name (indirect for name)", the name is the second word
    s = {l.split()[1 if "(indirect for" in l else -1] for l in sh("llvm-nm", "-gU", "--defined-only", "--arch=x86_64", path).stdout.splitlines() if l.strip()}
    for r in reexports(path):
        p = root + r
        if os.path.exists(p):
            s |= lib_exports(p, root)
    return frozenset(s)


def reexports(path):
    out, on = [], False
    for line in sh("llvm-objdump", "--macho", "--private-headers", path).stdout.splitlines():
        if "LC_REEXPORT_DYLIB" in line:
            on = True
        elif on and line.strip().startswith("name "):
            out.append(line.split()[1])
            on = False
    return out


def lib_name(p):
    """AppKit for a framework binary, libbz2 for /usr/lib/libbz2.1.0.dylib."""
    m = re.search(r"/([^/]+)\.framework/", p)
    if m:
        return m.group(1)
    return re.sub(r"(\.[0-9A-Z]+)*\.dylib$", "", os.path.basename(p))


def static_check(bundle, root):
    """Undefined strong imports of every Mach-O in the bundle that the system tree does not export."""
    files = [bundle] if os.path.isfile(bundle) else [os.path.join(dp, f) for dp, _, fs in os.walk(bundle) for f in fs]
    files = [f for f in files if not os.path.islink(f) and is_macho(f)]
    own = {os.path.basename(f) for f in files}
    libs, missing_libs, missing = {}, set(), {}
    for f in files:
        for l in sh("llvm-objdump", "--macho", "--dylibs-used", "--arch=x86_64", f).stdout.splitlines()[1:]:
            p = l.strip().split(" (")[0]
            if p.startswith("/") and ":" not in p:
                short = os.path.basename(p)
                short = re.sub(r"^lib|(\.[0-9A-Z]+)*\.dylib$", "", short) if p.endswith(".dylib") else short
                libs[short] = p
                if not os.path.exists(root + p):
                    missing_libs.add(p)
        for l in sh("llvm-nm", "-m", "-u", "--arch=x86_64", f).stdout.splitlines():
            m = re.search(r"external (\S+) \(from ([^)]+)\)( weak)?", l)
            if not m or m.group(3):
                continue
            sym, lib = m.group(1), m.group(2)
            p = libs.get(lib)
            if not p or p in missing_libs or lib in own:
                continue
            if sym not in lib_exports(root + p, root):
                missing.setdefault(lib, set()).add(sym)
    return {"macho_files": len(files), "missing_libraries": sorted(missing_libs),
            "missing_frameworks": sorted({lib_name(p) for p in missing_libs}),
            "missing_symbols": {k: sorted(v) for k, v in sorted(missing.items())},
            "missing_symbol_count": sum(len(v) for v in missing.values())}


# ---- the VM

def esp_range(img):
    """Byte offset and size of the first GPT partition, the ESP."""
    with open(img, "rb") as f:
        f.seek(512)
        hdr = f.read(92)
        lba = struct.unpack_from("<Q", hdr, 72)[0]
        f.seek(lba * 512)
        e = f.read(128)
    first, last = struct.unpack_from("<QQ", e, 32)
    return first * 512, (last - first + 1) * 512


def add_boot_args(disk, img, work, extra):
    """Append to the loader's boot-args.txt on the overlay's ESP, the image itself stays untouched."""
    off, size = esp_range(img)
    esp = os.path.join(work, "esp.img")
    with open(img, "rb") as f, open(esp, "wb") as o:
        f.seek(off)
        o.write(f.read(size))
    cur = sh("mtype", "-i", esp, "::/EFI/BOOT/boot-args.txt").stdout.strip()
    txt = os.path.join(work, "boot-args.txt")
    open(txt, "w").write((cur + " " + extra).strip())
    for name in ("boot-args.txt", "BOOTARGS.TXT"):
        sh("mcopy", "-o", "-i", esp, txt, "::/EFI/BOOT/" + name)
    r = sh("qemu-io", "-f", "qcow2", "-c", f"write -s {esp} {off} {size}", disk)
    os.remove(esp)
    if r.returncode:
        raise RuntimeError(f"could not write the ESP: {r.stderr.strip()[:200]}")


class VM:
    def __init__(self, image, work, mem="4G", boot_args="", size=None):
        # the serial console logs in as user with the first password loginwindow took from the boot-args
        m = re.search(r"pd_test_password=(\S+)", boot_args)
        self.password = m.group(1) if m else ""
        self.work = work
        os.makedirs(work, exist_ok=True)
        self.serial = os.path.join(work, "serial.sock")
        self.mon = os.path.join(work, "mon.sock")
        disk = os.path.join(work, "disk.qcow2")
        img = image
        if os.path.isdir(image):
            img = os.path.join(image, sorted(f for f in os.listdir(image) if f.endswith(".img"))[0])
        # the overlay must not be smaller than the image, or the tail of a big root partition is cut off
        vsize = max(16 << 30, os.path.getsize(os.path.realpath(img)))
        sh("qemu-img", "create", "-q", "-f", "qcow2", "-F", "raw", "-b", os.path.realpath(img), disk, str(vsize))
        if boot_args:
            add_boot_args(disk, os.path.realpath(img), work, boot_args)
        ovmf = os.environ.get("OVMF_FD", "")
        shutil.copy(os.path.join(ovmf, "OVMF_VARS.fd"), os.path.join(work, "vars.fd"))
        os.chmod(os.path.join(work, "vars.fd"), 0o644)
        args = ["qemu-system-x86_64", "-machine", "q35,accel=kvm", "-cpu", "host,host-phys-bits-limit=40",
                "-smp", "4", "-m", mem,
                "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}/OVMF_CODE.fd",
                "-drive", f"if=pflash,format=raw,file={work}/vars.fd",
                "-drive", f"file={disk},format=qcow2,if=none,id=d0", "-device", "ahci,id=ahci",
                "-device", "ide-hd,drive=d0,bus=ahci.0",
                "-netdev", "user,id=n0", "-device", "virtio-net,netdev=n0",
                "-chardev", f"socket,id=s0,path={self.serial},server=on,wait=off,logfile={work}/serial.log",
                "-serial", "chardev:s0", "-display", "none",
                # a WIDTHxHEIGHT size is the mode the std VGA offers the firmware first, through its EDID
                *(["-vga", "none", "-device", "VGA,edid=on,xres=%s,yres=%s" % tuple(size.split("x"))] if size else ["-vga", "std"]),
                "-monitor", f"unix:{self.mon},server,nowait"]
        self.proc = subprocess.Popen(args, stdout=open(os.path.join(work, "qemu.out"), "w"), stderr=subprocess.STDOUT)
        log("VM pid", self.proc.pid)
        self.sock = None
        self.seq = 0

    def connect(self):
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(self.serial)
                self.sock = s
                return
            except OSError:
                time.sleep(0.2)
        raise RuntimeError("serial socket never came up")

    def run(self, cmd, timeout=60):
        """One shell command over the serial console, its output back, None on timeout."""
        if not self.sock:
            self.connect()
        self.seq += 1
        tag = f"__pd{os.getpid()}_{self.seq}"
        # the marker is printed in two halves so the echoed command line never matches it, on a line of its own so
        # output without a trailing newline (curl -w %{http_code}) can't hide it
        self.sock.sendall(f"{cmd}; printf '\\n%s_%s\\n' {tag} end\n".encode())
        buf, end = b"", time.time() + timeout
        self.sock.settimeout(1)
        want = f"{tag}_end".encode()
        while time.time() < end:
            try:
                d = self.sock.recv(65536)
            except socket.timeout:
                continue
            if not d:
                break
            buf += d
            lines = buf.replace(b"\r", b"").split(b"\n")
            if want in lines:
                body = [l for l in lines[:lines.index(want)] if tag.encode() not in l]
                # the newline printed before the marker
                if body and body[-1] == b"":
                    body.pop()
                txt = re.sub(r"\x1b\[[0-9;?]*[a-zA-Z]|\x1b\(B", "", b"\n".join(body).decode(errors="replace"))
                return txt
        # a command that never finished keeps the shell busy and everything after it queued: interrupt it and wait
        # until the shell answers again, so the next command starts clean
        self.resync()
        return None

    def resync(self):
        for _ in range(3):
            try:
                self.sock.sendall(b"\x03\n")
            except OSError:
                return
            self.seq += 1
            tag = f"__pd{os.getpid()}_{self.seq}"
            self.sock.sendall(f"printf '%s_%s\\n' {tag} sync\n".encode())
            buf, end = b"", time.time() + 20
            while time.time() < end:
                try:
                    d = self.sock.recv(65536)
                except socket.timeout:
                    continue
                if not d:
                    return
                buf += d
                if f"{tag}_sync".encode() in buf.replace(b"\r", b"").split(b"\n"):
                    log("serial shell back after a timeout")
                    return

    def wait_shell(self, timeout):
        end = time.time() + timeout
        # nothing goes to the serial line while the loader runs: it reads keys there, an "s" boots single user
        slog = os.path.join(self.work, "serial.log")
        while time.time() < end:
            try:
                # images without serial=3 in their boot-args never print the kernel's line, the loader's comes first
                log = open(slog, "rb").read()
                if b"Kernel boot args" in log or b"jumping to kernel" in log:
                    break
            except OSError:
                pass
            time.sleep(1)
        while time.time() < end:
            try:
                self.login(end)
                if self.run("echo up", 5) is not None:
                    return True
            except OSError:
                self.sock = None
                time.sleep(2)
        return False

    def login(self, end):
        """Answers the console's login: with user and Password: with the test password, until a shell prompt comes
        back. A console that already has a shell returns at once."""
        if not self.sock:
            self.connect()
        self.sock.settimeout(1)
        self.sock.sendall(b"\n")
        buf = b""
        while time.time() < end:
            try:
                d = self.sock.recv(65536)
            except socket.timeout:
                d = None
            if d == b"":
                raise OSError("serial console closed")
            if d:
                buf += d
                continue
            # a second with nothing new, so whatever is last on the line is waiting for an answer
            # zsh pads its prompt with NULs on some consoles, they would hide the prompt's last character
            tail = re.sub(rb"\x1b\[[0-9;?]*[a-zA-Z]|\x1b\(B", b"", buf.replace(b"\r", b"").replace(b"\0", b"")).rstrip()
            buf = b""
            if tail.endswith(b"login:"):
                self.sock.sendall(b"user\n")
            elif tail.endswith(b"Password:"):
                self.sock.sendall(self.password.encode() + b"\n")
            elif tail.endswith((b"%", b"#", b"$")):
                return True
            else:
                self.sock.sendall(b"\n")
        return False

    def monitor(self, cmd):
        s = socket.socket(socket.AF_UNIX)
        s.connect(self.mon)
        s.settimeout(5)
        try:
            s.recv(4096)
            s.sendall((cmd + "\n").encode())
            time.sleep(0.5)
            s.recv(4096)
        except socket.timeout:
            pass
        s.close()

    def screendump(self, path):
        if os.path.exists(path):
            os.remove(path)
        self.monitor(f"screendump {path}")
        for _ in range(20):
            if os.path.exists(path) and os.path.getsize(path) > 0:
                time.sleep(0.3)
                return read_ppm(path)
            time.sleep(0.3)
        return None

    def stop(self):
        try:
            self.run("sync", 20)
        except OSError:
            pass
        try:
            self.monitor("quit")
        except OSError:
            pass
        try:
            self.proc.wait(20)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        log("VM stopped")


class Local:
    """The machine itself as the guest: VM's run() and screendump() for a test run on PureDarwin, pd-selftest's
    backend. Screenshots come from the compositor through swcsnap, None when it is not there or fails."""
    def __init__(self, work):
        self.work = work
        os.makedirs(work, exist_ok=True)

    def run(self, cmd, timeout=60):
        """cmd in /bin/sh, its output back, None on timeout. The output goes to a file, not a pipe: run_app starts
        the app in the background, and a pipe would stay open as long as the app runs."""
        out = os.path.join(self.work, "run.out")
        with open(out, "wb") as f:
            p = subprocess.Popen(["/bin/sh", "-c", cmd], stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT)
            try:
                p.wait(timeout)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
                return None
        return open(out, "rb").read().decode(errors="replace")

    def screendump(self, path):
        if os.path.exists(path):
            os.remove(path)
        self.run(f"env {GUI_ENV} swcsnap image '{path}'", 30)
        if os.path.exists(path) and os.path.getsize(path) > 0:
            try:
                return read_ppm(path)
            except (AttributeError, ValueError, IndexError):
                return None
        return None


# ---- images

def read_ppm(path):
    data = open(path, "rb").read()
    parts, i = [], 0
    while len(parts) < 4:
        m = re.compile(rb"\s*(#[^\n]*\n\s*)*(\S+)").match(data, i)
        parts.append(m.group(2))
        i = m.end()
    w, h = int(parts[1]), int(parts[2])
    px, row = data[i + 1:], w * 3
    # qemu 11 pads each row of a screendump to four bytes, so a width such as 1366 comes out sheared
    stride = len(px) // h if h else row
    if stride > row and stride == (row + 3) & ~3:
        px = b"".join(px[y * stride:y * stride + row] for y in range(h))
    return w, h, px[:w * h * 3]


def write_png(img, path, step=1):
    w, h, px = img
    ow, oh = w // step, h // step
    raw = bytearray()
    for y in range(oh):
        row = px[(y * step) * w * 3:(y * step + 1) * w * 3]
        raw.append(0)
        for x in range(ow):
            raw += row[x * step * 3:x * step * 3 + 3]

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", ow, oh, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def window_check(base, img, top=0, bottom=0, least=0.01):
    """Share of the screen that changed against the desktop alone, and whether that change has real content.
    top and bottom are rows left out, a menu bar and a dock that change with any app."""
    if not base or not img or base[:2] != img[:2]:
        return {"changed": None, "window": False}
    w, h, a = base
    b = img[2]
    changed, colours = 0, set()
    rows = range(top - top % 4, h - bottom, 4)
    # every 4th pixel of every 4th row is plenty for a yes or no
    for y in rows:
        o = y * w * 3
        for x in range(0, w * 3, 12):
            i = o + x
            if abs(a[i] - b[i]) + abs(a[i + 1] - b[i + 1]) + abs(a[i + 2] - b[i + 2]) > 48:
                changed += 1
                if len(colours) < 64:
                    colours.add((b[i] >> 4, b[i + 1] >> 4, b[i + 2] >> 4))
    share = changed / (max(len(rows), 1) * (w // 4))
    # a dark, flat window (an editor's) has few colours, a large change is a window all the same
    return {"changed": round(share * 100, 2), "window": share > least and (len(colours) >= 4 or share > 0.2)}


# ---- install and run

class Serve:
    """A one-directory HTTP server the guest pulls app tarballs from, at 10.0.2.2."""
    def __init__(self, root):
        h = functools.partial(http.server.SimpleHTTPRequestHandler, directory=root)
        h.log_message = lambda *a: None
        self.srv = socketserver.TCPServer(("127.0.0.1", 0), h)
        self.port = self.srv.server_address[1]
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def close(self):
        self.srv.shutdown()


def make_tar(stage, app, bundle):
    # dmg and pkg extraction can drop the exec bits, Mach-O files and Contents/MacOS get them back
    files = [bundle] if os.path.isfile(bundle) else [os.path.join(dp, f) for dp, _, fs in os.walk(bundle) for f in fs]
    for f in files:
        if not os.path.islink(f) and (is_macho(f) or "/Contents/MacOS/" in f):
            os.chmod(f, 0o755)
    tar = os.path.join(stage, app["name"] + ".tar")
    sh("tar", "-cf", tar, "-C", os.path.dirname(bundle), os.path.basename(bundle))
    return tar


def install_tar(vm, srv, stage, app, bundle):
    """The default installer: tar the bundle on the host, the guest curls and unpacks it under /Applications."""
    tar = make_tar(stage, app, bundle)
    dest = "/usr/local/bin" if app.get("cli") else "/Applications"
    # streamed straight into tar: the guest's disk is slow, a copy in /tmp first would write everything twice.
    # The time allowed grows with the size, about 3 s per MB on the ext4 root
    mb = os.path.getsize(tar) // 2**20
    # app names can have spaces, the URL is escaped and quoted, -f keeps an error page out of tar
    url = f"http://10.0.2.2:{srv.port}/{urllib.parse.quote(app['name'])}.tar"
    out = vm.run(f"sudo -n mkdir -p {dest} && curl -sf '{url}' | sudo -n tar -xf - -C {dest}"
                 f" && echo INSTALLED", max(600, mb * 3))
    os.remove(tar)
    if not out or "INSTALLED" not in out:
        # what the guest said, for the result's notes
        app["_install_out"] = (out or "timed out")[-400:]
        return None
    return os.path.join(dest, os.path.basename(bundle))


def install_cmd(template):
    """An installer from a command template, run in the guest with {url} and {name}, printing the installed path."""
    def install(vm, srv, stage, app, bundle):
        tar = make_tar(stage, app, bundle)
        out = vm.run(template.format(url=f"http://10.0.2.2:{srv.port}/{urllib.parse.quote(app['name'])}.tar", name=os.path.basename(bundle)), 600)
        os.remove(tar)
        return out.strip().splitlines()[-1] if out and out.strip() else None
    return install


def parse_log(text):
    r = {"dyld": [], "unrecognized": [], "exceptions": []}
    for l in text.splitlines():
        if "dyld" in l and ("not found" in l or "not loaded" in l or "missing" in l):
            r["dyld"].append(l.strip()[:300])
        m = re.search(r"PD-UNRECOGNIZED\s+([-+]\[[^\]]+\])", l)
        if m and m.group(1) not in r["unrecognized"]:
            r["unrecognized"].append(m.group(1))
        if "uncaught exception" in l.lower() or "Terminating app due to" in l:
            r["exceptions"].append(l.strip()[:300])
    m = None
    for l in r["dyld"]:
        m = re.search(r"Symbol not found: '?([^'\s]+)", l) or re.search(r"Library not loaded: '?([^'\s]+)", l)
        if m:
            break
    r["first_dyld"] = m.group(1) if m else (r["dyld"][0] if r["dyld"] else None)
    r["dyld"] = r["dyld"][:10]
    r["exceptions"] = r["exceptions"][:5]
    return r


def guest_kill(vm, pidfile):
    # the app and everything it started, children first
    vm.run(f"P=$(cat {pidfile} 2>/dev/null); [ -n \"$P\" ] && {{ for c in $(ps -axo pid=,ppid= | awk -v p=$P '$2==p{{print $1}}');"
           f" do kill -9 $c; done; kill -9 $P; }} 2>/dev/null; true", 30)


def classify(app, r, alive, code):
    if r["first_dyld"] and not alive:
        return "dyld-error"
    if r["exceptions"] and not alive:
        return "exception"
    if code is not None and code >= 128:
        return "crashed"
    if app.get("cli"):
        return "ok" if code == 0 else ("hang" if alive else "exited")
    if alive:
        return "launches" if r.get("window") else "no-window"
    return "exited"


def run_app(vm, app, path, outdir, base, settle, remove=True):
    n = app["name"]
    exe = path if app.get("cli") else f"{path}/Contents/MacOS/{app['_exe']}"
    args = " ".join(f"'{a}'" for a in app.get("args", []))
    # the guest shell sees these unquoted, so no spaces
    g = n.replace(" ", "_")
    L, X, P = f"/tmp/compat/{g}.log", f"/tmp/compat/{g}.exit", f"/tmp/compat/{g}.pid"
    for line in app.get("setup", []):
        vm.run(line, 20)
    vm.run(f"mkdir -p /tmp/compat; rm -f {L} {X} {P}; (sh -c 'echo $$ > {P}; exec {GUI_LAUNCH} env {GUI_ENV} {app.get("env", "")} \"$0\" \"$@\"' '{exe}' {args} > {L} 2>&1; echo $? > {X}) &", 20)
    end = time.time() + settle
    code = None
    while time.time() < end:
        time.sleep(3)
        c = vm.run(f"cat {X} 2>/dev/null", 15)
        if c and c.strip().isdigit():
            code = int(c.strip())
            break
    img = None if app.get("cli") else vm.screendump(os.path.join(vm.work, "shot.ppm"))
    alive = code is None
    text = vm.run(f"tail -c 20000 {L}", 30) or ""
    if alive:
        guest_kill(vm, P)
    r = {"name": n, "toolkit": app.get("toolkit", ""), "exit": code, "alive_after": settle if alive else None}
    r.update(parse_log(text))
    r["log_tail"] = text[-3000:]
    with open(os.path.join(outdir, n + ".log"), "w") as f:
        f.write(text)
    if img:
        write_png(img, os.path.join(outdir, n + ".png"))
        r["screenshot"] = n + ".png"
        # the menu bar and the Dock change with any app that starts, and the Terminal the run is typed
        # into dims its title bar when another app comes forward, about 2 percent of the screen
        r.update(window_check(base, img, top=img[1] * 4 // 100, bottom=img[1] * 10 // 100, least=0.03))
    r["status"] = classify(app, r, alive, code)
    # helpers that left the app's process group (browsers start many) would stay on screen for the next app
    # an app that was already installed (pd-selftest) stays, only what was installed for the run is removed
    vm.run(f"pkill -9 -f '{path}/'; sleep 2" + (f"; sudo -n rm -rf '{path}'" if remove else ""), 60)
    return r


# ---- pdlinux

class PdLinux:
    """pdlinux's desktop-x11.sh on a private Xvfb display and a private run directory, one app per desktop."""
    def __init__(self, pdlinux, root, work, size="1280x800"):
        self.root, self.work = root.rstrip("/"), work
        self.desktop = os.path.join(pdlinux, "share/pdlinux/desktop-x11.sh")
        os.makedirs(work, exist_ok=True)
        # a display number nobody holds, never :0
        n = next(n for n in range(140, 400) if not os.path.exists(f"/tmp/.X11-unix/X{n}") and not os.path.exists(f"/tmp/.X{n}-lock"))
        self.display = f":{n}"
        self.xvfb = subprocess.Popen(["Xvfb", self.display, "-screen", "0", size + "x24", "-nolisten", "tcp"],
                                     stdout=subprocess.DEVNULL, stderr=open(os.path.join(work, "xvfb.log"), "w"))
        for _ in range(50):
            if os.path.exists(f"/tmp/.X11-unix/X{n}"):
                break
            time.sleep(0.2)
        log("Xvfb", self.display, "pid", self.xvfb.pid)
        self.env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "XAUTHORITY") and not k.startswith(("PD_", "PDLINUX"))}
        self.env.update(DISPLAY=self.display, PD_RUN=os.path.join(work, "run"), PD_ROOT=self.root,
                        PDLINUX=os.path.join(pdlinux, "bin/pdlinux"), PD_OBJC_UNRECOGNIZED="continue", PD_SHELL_USER="root")
        self.run_dir = self.env["PD_RUN"]

    def desk(self, *a, timeout=120):
        return subprocess.run(["bash", self.desktop, *a], env=self.env, capture_output=True, text=True, timeout=timeout)

    def screendump(self, path):
        r = subprocess.run(f"xwd -root -silent -display {self.display} | magick xwd:- ppm:{path}", shell=True, capture_output=True)
        return read_ppm(path) if r.returncode == 0 and os.path.exists(path) else None

    def mapped_windows(self):
        """Top-level windows mapped on the display and larger than a few pixels, None when xwininfo is not there."""
        r = subprocess.run(["xwininfo", "-root", "-children", "-display", self.display], capture_output=True, text=True)
        if r.returncode:
            return None
        n = 0
        for wid in re.findall(r"^\s+(0x[0-9a-f]+) ", r.stdout, re.M):
            i = subprocess.run(["xwininfo", "-id", wid, "-display", self.display], capture_output=True, text=True).stdout
            w, h = re.search(r"Width: (\d+)", i), re.search(r"Height: (\d+)", i)
            if "IsViewable" in i and w and h and int(w.group(1)) > 32 and int(h.group(1)) > 32:
                n += 1
        return n

    def shell(self, cmd, timeout):
        """cmd in the guest's zsh as root, (exit code or None on timeout, output)."""
        p = subprocess.Popen(["bash", self.desktop, "shell", "-c", cmd], env=self.env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, start_new_session=True)
        try:
            out, _ = p.communicate(timeout=timeout)
            return p.returncode, out.decode(errors="replace")
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, 9)
            out, _ = p.communicate()
            return None, out.decode(errors="replace")

    def run_app(self, app, bundle, exe, outdir, settle):
        n = app["name"]
        saved = self.env
        self.env = dict(saved, **dict(x.split("=", 1) for x in app.get("env", "").split()))
        shutil.rmtree(self.run_dir, ignore_errors=True)
        self.desk("start", self.root)
        try:
            base = self.screendump(os.path.join(self.work, "base.ppm"))
            for line in app.get("setup", []):
                self.shell(line, 30)
            gexe = "/Volumes/Linux" + os.path.realpath(exe)
            args = " ".join(f"'{a}'" for a in app.get("args", []))
            p = subprocess.Popen(["bash", self.desktop, "shell", "-c", f"'{gexe}' {args}"], env=self.env,
                                 stdout=open(os.path.join(self.work, n + ".out"), "w"), stderr=subprocess.STDOUT,
                                 stdin=subprocess.DEVNULL, start_new_session=True)
            try:
                code = p.wait(settle)
            except subprocess.TimeoutExpired:
                code = None
            img = None if app.get("cli") else self.screendump(os.path.join(self.work, "shot.ppm"))
            mapped = None if app.get("cli") else self.mapped_windows()
            alive = code is None
            if alive:
                os.killpg(p.pid, 9)
                p.wait()
        finally:
            self.desk("stop")
            self.env = saved
        text = open(os.path.join(self.work, n + ".out"), errors="replace").read()[-20000:]
        pl = os.path.join(self.run_dir, "pdlinux.log")
        if os.path.exists(pl):
            text += "\n--- pdlinux.log\n" + open(pl, errors="replace").read()[-8000:]
        r = {"name": n, "toolkit": app.get("toolkit", ""), "exit": code, "alive_after": settle if alive else None}
        r.update(parse_log(text))
        r["log_tail"] = text[-3000:]
        with open(os.path.join(outdir, n + "-pdlinux.log"), "w") as f:
            f.write(text)
        if img:
            write_png(img, os.path.join(outdir, n + "-pdlinux.png"))
            r["screenshot"] = n + "-pdlinux.png"
            r.update(window_check(base, img))
        if mapped is not None:
            # the X server knows: a mapped top-level window is a window, whatever the pixels say
            r["mapped_windows"] = mapped
            r["window"] = mapped > 0
        r["status"] = classify(app, r, alive, code)
        return r

    def stop(self):
        self.xvfb.terminate()
        try:
            self.xvfb.wait(10)
        except subprocess.TimeoutExpired:
            self.xvfb.kill()
        log("Xvfb stopped")


# ---- report

def summary(results, prev, title):
    rows = []
    reg = []
    for r in results:
        p = prev.get(r["name"])
        delta = ""
        if p:
            a, b = RANK.get(p["status"], 9), RANK.get(r["status"], 9)
            if b > a:
                delta = f"REGRESSED from {p['status']}"
                reg.append(r["name"])
            elif b < a:
                delta = f"improved from {p['status']}"
            pm, cm = p.get("static", {}).get("missing_symbol_count"), r.get("static", {}).get("missing_symbol_count")
            if pm is not None and cm is not None and pm != cm:
                delta += f" missing {pm}->{cm}"
        rows.append((r, delta.strip()))
    md = [f"# {title}", "", f"{len(results)} apps, {sum(1 for r in results if r['status'] in ('ok', 'launches'))} launch or run cleanly"
          + (f", {len(reg)} regressed: {', '.join(reg)}" if reg else "") + ".", "",
          "Made by tools/compat/compat.py (`nix run .#app-compat -- --publish ~/pd-compat-reports`). Missing imports are the app's"
          " strong undefined symbols that the image's system tree does not export, screen changed is the share of the"
          " screen that differs from the bare desktop after the settle time.", "",
          "| App | Toolkit | Status | Missing imports (static) | First dyld error | Unrecognized selectors | Exceptions | Screen changed | Change |",
          "|---|---|---|---|---|---|---|---|---|"]
    for r, d in rows:
        s = r.get("static", {})
        miss = s.get("missing_symbol_count", "")
        if s.get("missing_libraries"):
            miss = f"{miss} + {len(s['missing_libraries'])} libs"
        md.append(f"| {r['name']} | {r.get('toolkit', '')} | {r['status']} | {miss} | {(r.get('first_dyld') or '')[:80]} | "
                  f"{len(r.get('unrecognized', []))} | {len(r.get('exceptions', []))} | "
                  f"{'' if r.get('changed') is None else str(r['changed']) + '%'} | {'**' + d + '**' if 'REGRESSED' in d else d} |")
    md += ["", "## Missing imports by app", ""]
    for r in results:
        s = r.get("static", {})
        if s.get("missing_libraries") or s.get("missing_symbols"):
            md.append(f"- {r['name']}: " + "; ".join(
                [f"no {p}" for p in s.get("missing_libraries", [])] +
                [f"{lib} {len(v)} ({', '.join(v[:4])}{', ...' if len(v) > 4 else ''})" for lib, v in s.get("missing_symbols", {}).items()]))
    h = ["<!doctype html><meta charset=utf-8><title>" + html.escape(title) + "</title>",
         "<style>body{font:14px sans-serif;margin:16px;background:#fff;color:#111}table{border-collapse:collapse}"
         "td,th{border:1px solid #ccc;padding:4px 8px;vertical-align:top}.bad{background:#fdd}.good{background:#dfd}"
         "img{width:240px}</style>", f"<h1>{html.escape(title)}</h1><table><tr><th>App<th>Toolkit<th>Status<th>Missing"
         "<th>First dyld error<th>Unrecognized<th>Exceptions<th>Change<th>Screenshot"]
    for r, d in rows:
        cls = "bad" if "REGRESSED" in d else ("good" if r["status"] in ("ok", "works", "launches") else "")
        s = r.get("static", {})
        h.append(f"<tr class={cls}><td>{html.escape(r['name'])}<td>{html.escape(r.get('toolkit', ''))}<td>{r['status']}"
                 f"<td>{s.get('missing_symbol_count', '')}<td>{html.escape(r.get('first_dyld') or '')}"
                 f"<td>{html.escape(' '.join(r.get('unrecognized', [])[:8]))}<td>{html.escape(' '.join(r.get('exceptions', [])[:1]))}"
                 f"<td>{html.escape(d)}<td>" + (f"<img src='{r['screenshot']}'>" if r.get("screenshot") else ""))
    h.append("</table>")
    return "\n".join(md) + "\n", "\n".join(h) + "\n", reg


def git_rev(path):
    r = sh("git", "-C", path, "rev-parse", "HEAD") if path and os.path.isdir(path) else None
    return r.stdout.strip() if r and r.returncode == 0 else ""


def commit_date(rev):
    """The author date of rev (a rebase resets committer dates) in the checkout compat.py runs from, empty when it is not there."""
    r = sh("git", "-C", HERE, "log", "-1", "--format=%aI", rev) if rev and rev != "unknown" else None
    return r.stdout.strip() if r and r.returncode == 0 else ""


def to_record(app, r, backend, run, date):
    """The flat result compat.py works with, as a compatdb record."""
    rt = None
    if "exit" in r:
        rt = {k: r.get(k) for k in ("exit", "alive_after", "first_dyld", "dyld", "unrecognized", "exceptions", "changed", "window", "mapped_windows")}
    rec = compatdb.result(app, backend, run, r["status"], static=r.get("static"), runtime=rt,
                          notes=r.get("error", "") or app.get("notes", ""), date=date)
    return rec


def record_manual(a, apps):
    """--record: a result from a hand-run script, for apps.json entries marked manual."""
    app = next((x for x in apps if x["name"] == a.record), None)
    if not app:
        sys.exit(f"compat: {a.record} is not in {a.apps}")
    app = dict(app, _version=a.version or app.get("version", ""))
    kind = a.backend
    backend = {"kind": kind, "puredarwin_commit": a.pd_commit or "unknown", "commit_date": a.commit_date or commit_date(a.pd_commit)}
    if a.reported_by:
        backend["reported_by"] = a.reported_by
    if kind == "brackish":
        backend.pop("puredarwin_commit")
        backend.pop("commit_date")
    elif kind == "pdlinux":
        backend["pdlinux_commit"] = a.pdlinux_commit or "unknown"
    else:
        backend["image"] = a.image_name
    rec = compatdb.result(app, backend, a.run_id or datetime.datetime.now().strftime("%Y%m%d-%H%M%S"), a.status,
                          notes=a.notes or "", date=a.date, tested_by="manual")
    print(compatdb.write(a.db, rec, a.screenshot, a.log))
    compatdb.build_index(a.db, apps)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--image", help="image dir or raw puredarwin.img (the desktop image), runs the pd-vm backend")
    ap.add_argument("--image-name", default="image-wayland", help="the flake attr the image was built from")
    ap.add_argument("--systree", help="the image's system tree, for the static check")
    ap.add_argument("--pdlinux", help="pdlinux's build output (bin/pdlinux, share/pdlinux), runs the pdlinux backend")
    ap.add_argument("--pdlinux-root", help="the system tree pdlinux runs on")
    ap.add_argument("--backends", default="", help="pd-vm,pdlinux: limit the backends, default every one given")
    ap.add_argument("--pd-commit", default=os.environ.get("PD_COMMIT", ""))
    ap.add_argument("--commit-date", default="", help="the PureDarwin commit's date, looked up with git when not given")
    ap.add_argument("--pdlinux-commit", default=os.environ.get("PDLINUX_COMMIT", ""))
    ap.add_argument("--flake", default=".", help="the PureDarwin flake source entries are built from")
    ap.add_argument("--apps", default=os.path.join(HERE, "apps.json"))
    ap.add_argument("--only", default="")
    ap.add_argument("--cache", default=os.path.expanduser("~/.cache/pd-compat/apps"))
    ap.add_argument("--out", default=os.path.expanduser("~/.cache/pd-compat/runs"))
    ap.add_argument("--db", help="the compatibility database to add this run's results to, outside the tree")
    ap.add_argument("--publish", help="copy the report and JSON here, e.g. ~/pd-compat-reports, outside the tree")
    ap.add_argument("--static-only", action="store_true")
    ap.add_argument("--installer", help="guest command template with {url} and {name}, printing the installed path")
    ap.add_argument("--settle", type=int, default=40, help="seconds an app gets before the screenshot")
    ap.add_argument("--boot-timeout", type=int, default=300)
    ap.add_argument("--keep-apps", action="store_true", help="keep downloads in the cache")
    g = ap.add_argument_group("manual results (--record NAME --db DB --backend B --status S)")
    g.add_argument("--record", help="record a hand-run result for this apps.json entry")
    g.add_argument("--backend", default="pdlinux", help="pd-vm, pdlinux, brackish or another runtime's name")
    g.add_argument("--reported-by", default="", help="who reported the result, when it was not run here")
    g.add_argument("--status", choices=compatdb.STATUSES)
    g.add_argument("--version", default="")
    g.add_argument("--screenshot")
    g.add_argument("--log")
    g.add_argument("--notes")
    g.add_argument("--date", help="ISO 8601, default now")
    g.add_argument("--run-id")
    a = ap.parse_args()

    apps = json.load(open(a.apps))["apps"]
    a.pd_commit = a.pd_commit or git_rev(HERE)
    # the full hash, so short and long spellings of one commit land in one series
    full = sh("git", "-C", HERE, "rev-parse", "--verify", "-q", a.pd_commit + "^{commit}") if a.pd_commit else None
    if full and full.returncode == 0:
        a.pd_commit = full.stdout.strip()
    if a.record:
        if not (a.db and a.status):
            sys.exit("compat: --record needs --db and --status")
        return record_manual(a, apps)
    if not a.systree:
        sys.exit("compat: --systree is required")
    # hand-run entries get their results through --record
    apps = [x for x in apps if not x.get("manual")]
    if a.only:
        apps = [x for x in apps if x["name"] in a.only.split(",")]
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    date = compatdb.now()
    prevs = sorted(d for d in os.listdir(a.out)) if os.path.isdir(a.out) else []
    prev = {}
    pfile = os.path.join(a.out, prevs[-1], "results.json") if prevs else (os.path.join(a.publish, "results.json") if a.publish else "")
    if pfile and os.path.exists(pfile):
        prev = {r["name"]: r for r in json.load(open(pfile))["results"] if "backend" not in r or r["backend"] == "pd-vm"}
    outdir = os.path.join(a.out, stamp)
    os.makedirs(outdir)
    root = a.systree.rstrip("/")
    want = set(a.backends.split(",")) if a.backends else set(compatdb.BACKENDS)
    run_vm = "pd-vm" in want and a.image and not a.static_only
    run_pdl = "pdlinux" in want and a.pdlinux and a.pdlinux_root and not a.static_only

    results, bundles = [], {}
    for app in apps:
        r = {"name": app["name"], "toolkit": app.get("toolkit", ""), "status": "skipped"}
        try:
            b = fetch(app, a.cache, a.flake)
            bundles[app["name"]] = b
            app["_exe"] = os.path.basename(executable(b, app))
            # the version the bundle says it is, so every result logs exactly what ran
            try:
                with open(os.path.join(b, "Contents/Info.plist"), "rb") as f:
                    v = plistlib.load(f).get("CFBundleShortVersionString")
                if v:
                    app["_version"] = str(v)
            except (OSError, plistlib.InvalidFileException, ValueError):
                pass
            r["static"] = static_check(b, root)
            log(app["name"], "static:", r["static"]["missing_symbol_count"], "missing symbols,",
                len(r["static"]["missing_libraries"]), "missing libraries")
        except Exception as e:
            r.update(status="fetch-failed", error=str(e)[:300])
            log(app["name"], "fetch failed:", e)
        results.append(r)
    pdl_results = [dict(r, backend="pdlinux") for r in results]

    if run_vm:
        srv = Serve(a.cache)
        install = install_cmd(a.installer) if a.installer else install_tar
        vm = None
        try:
            # the compositor sometimes never comes up at boot (argon-session times out waiting for wayland-0),
            # a fresh boot gets past it
            for attempt in range(3):
                vm = VM(a.image, os.path.join(outdir, "vm"), boot_args=TEST_BOOT_ARGS + " serial=3")
                if not vm.wait_shell(a.boot_timeout):
                    raise RuntimeError("no shell on the serial console")
                up = False
                for _ in range(30):
                    if "yes" in (vm.run("sudo -n test -S /var/run/user/0/wayland-0 && pgrep -f Dock.app >/dev/null && echo yes", 10) or ""):
                        up = True
                        break
                    time.sleep(3)
                if up:
                    break
                log("no desktop after boot, booting again")
                vm.stop()
                shutil.rmtree(os.path.join(outdir, "vm"), ignore_errors=True)
            else:
                raise RuntimeError("the desktop never came up")
            time.sleep(10)
            # the guest network can come up after the desktop, installs fail silently until it reaches the host
            for _ in range(60):
                if "200" in (vm.run(f"curl -s -o /dev/null -w %{{http_code}} http://10.0.2.2:{srv.port}/", 15) or ""):
                    break
                time.sleep(2)
            else:
                log("the host server is not reachable from the guest")
            base = vm.screendump(os.path.join(vm.work, "base.ppm"))
            if base:
                write_png(base, os.path.join(outdir, "desktop.png"))
            for app, r in zip(apps, results):
                if r["status"] == "fetch-failed" or "pd-vm" not in app.get("backends", compatdb.BACKENDS):
                    continue
                log(app["name"], "installing")
                path = install(vm, srv, a.cache, app, bundles[app["name"]])
                if not path and app.get("_install_out") != "timed out":
                    log(app["name"], "install failed, trying once more")
                    path = install(vm, srv, a.cache, app, bundles[app["name"]])
                if not path:
                    r["status"] = "install-failed"
                    r["error"] = "install: " + app.get("_install_out", "")
                    continue
                log(app["name"], "running")
                r.update(run_app(vm, app, path, outdir, base, a.settle))
                log(app["name"], r["status"])
        except Exception as e:
            log("VM run stopped:", e)
        finally:
            srv.close()
            if vm:
                vm.stop()
            shutil.rmtree(os.path.join(outdir, "vm"), ignore_errors=True)

    if run_pdl:
        pl = PdLinux(a.pdlinux, a.pdlinux_root, os.path.join(outdir, "pdlinux"))
        try:
            for app, r in zip(apps, pdl_results):
                if r["status"] == "fetch-failed" or "pdlinux" not in app.get("backends", compatdb.BACKENDS):
                    continue
                log(app["name"], "running on pdlinux")
                b = bundles[app["name"]]
                try:
                    r.update(pl.run_app(app, b, executable(b, app), outdir, a.settle))
                except Exception as e:
                    r.update(status="skipped", error=f"pdlinux run failed: {e}"[:300])
                log(app["name"], "pdlinux:", r["status"])
        finally:
            pl.stop()
            shutil.rmtree(os.path.join(outdir, "pdlinux"), ignore_errors=True)

    if a.db:
        cdate = a.commit_date or commit_date(a.pd_commit)
        if a.static_only or not (run_vm or run_pdl):
            vmb = {"kind": "static", "systree": os.path.realpath(root)}
        else:
            vmb = {"kind": "pd-vm", "image": a.image_name, "image_path": os.path.realpath(a.image) if a.image else "",
               "puredarwin_commit": a.pd_commit or "unknown"}
        vmb.update(puredarwin_commit=a.pd_commit or "unknown", commit_date=cdate)
        plb = {"kind": "pdlinux", "commit_date": cdate, "pdlinux_commit": a.pdlinux_commit or "unknown", "puredarwin_commit": a.pd_commit or "unknown",
               "tree": os.path.realpath(a.pdlinux_root) if a.pdlinux_root else ""}
        for app, r, p in zip(apps, results, pdl_results):
            for res, be, on, kind in ((r, vmb, run_vm or vmb["kind"] == "static", vmb["kind"]), (p, plb, run_pdl, "pdlinux")):
                if not on or (kind != "static" and kind not in app.get("backends", compatdb.BACKENDS)):
                    continue
                shot = os.path.join(outdir, res["screenshot"]) if res.get("screenshot") else None
                lg = os.path.join(outdir, res["name"] + ("-pdlinux.log" if kind == "pdlinux" else ".log"))
                compatdb.write(a.db, to_record(app, res, be, stamp, date), shot, lg)
        compatdb.build_index(a.db, json.load(open(a.apps))["apps"])
        log("results in", a.db)

    if not a.keep_apps:
        for app in apps:
            shutil.rmtree(os.path.join(a.cache, app["name"]), ignore_errors=True)
    title = f"App compatibility run {stamp}"
    ran_pdl = [p for p in pdl_results if p["status"] != "skipped" or "error" in p] if run_pdl else []
    shown = (results if run_vm or a.static_only or not run_pdl else []) + [dict(p, name=p["name"] + " (pdlinux)") for p in ran_pdl]
    md, page, reg = summary(shown, prev, title)
    allres = results + ran_pdl
    json.dump({"run": stamp, "results": allres}, open(os.path.join(outdir, "results.json"), "w"), indent=1)
    open(os.path.join(outdir, "summary.md"), "w").write(md)
    open(os.path.join(outdir, "summary.html"), "w").write(page)
    if a.publish:
        os.makedirs(a.publish, exist_ok=True)
        for f in ("results.json", "summary.md"):
            shutil.copy(os.path.join(outdir, f), a.publish)
    print(md)
    log("report in", outdir)
    sys.exit(1 if reg else 0)


if __name__ == "__main__":
    main()
