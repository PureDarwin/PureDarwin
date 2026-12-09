# drive.py - types into the VM through the qemu monitor while vmtest.sh runs (sendkey and screendump, no agent in
# the guest): logs in, starts /tmp/ai-g in the session's Terminal, and answers each dialog the markers announce.
#   usage: python3 drive.py SERIAL_LOG SHOTS_DIR MONITOR_SOCKET
import os, socket, sys, time
serial, shots, sock = sys.argv[1:4]
os.makedirs(shots, exist_ok=True)
def mon(cmds, wait=1.0):
    s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(3)
    time.sleep(0.3)
    for c in cmds:
        s.sendall((c + "\n").encode()); time.sleep(0.12)
    time.sleep(wait)
    try: s.recv(65536)
    except Exception: pass
    s.close()
keys = {" ": "spc", "/": "slash", "\t": "tab", "\n": "ret", "-": "minus", ".": "dot"}
def typ(text):
    for k in text: mon(["sendkey " + keys.get(k, k) + " 40"], 0.3)
def shot(name): mon([f"screendump {shots}/{name}.ppm"], 3)
def wait_for(marker, limit=3000):
    t0 = time.time()
    while time.time() - t0 < limit:
        try:
            if marker.encode() in open(serial, "rb").read(): return True
        except FileNotFoundError: pass
        time.sleep(2)
    return False
def answer(tag, name, pw, delay=14):
    time.sleep(delay); shot(f"{tag}-dialog")
    typ(name + "\n"); time.sleep(1); typ(pw); shot(f"{tag}-typed"); typ("\n")
if not wait_for("G1 READY"): sys.exit("no G1 READY")
time.sleep(3); shot("00-before")
# images from the a690 merge boot to loginwindow's first-login screen: New Password, then Verify Password
typ("userpw\n"); time.sleep(3); typ("userpw\n"); time.sleep(45)
shot("01-session")
typ("sh /tmp/ai-g\n")
if not wait_for("AI-MARK A1"): sys.exit("no A1")
for i in range(3):                       # three wrong passwords, each a fresh dialog
    answer(f"A1-{i+1}", "user", f"wrong{i+1}", 14 if i == 0 else 9)
time.sleep(8); shot("A1-after")
if not wait_for("AI-MARK A2"): sys.exit("no A2")
time.sleep(14); shot("A2-dialog"); mon(["sendkey esc 40"], 1); time.sleep(6); shot("A2-after")
if not wait_for("AI-MARK A3"): sys.exit("no A3")
answer("A3", "user", "userpw"); time.sleep(10); shot("A3-after")
if not wait_for("AI-MARK A4"): sys.exit("no A4")
answer("A4", "user", "userpw"); time.sleep(10); shot("A4-after")
if not wait_for("AI-MARK A5"): sys.exit("no A5")
answer("A5", "user", "userpw"); time.sleep(10); shot("A5-after")
if not wait_for("AI-MARK N1"): sys.exit("no N1")
for i in range(3):                       # a non-admin's own password: not accepted, three tries
    answer(f"N1-{i+1}", "pnon", "nonpw", 14 if i == 0 else 9)
time.sleep(8); shot("N1-after")
if not wait_for("AI-MARK N2"): sys.exit("no N2")
answer("N2", "padmin", "adminpw"); time.sleep(10); shot("N2-after")
if not wait_for("AI-MARK DONE"): sys.exit("no DONE")
print("drive done")
