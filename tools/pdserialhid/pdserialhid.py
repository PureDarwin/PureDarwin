#!/usr/bin/env python3
# Drive PDSerialHID from the host end of a PureDarwin machine's serial console.
#
# PDSerialHID turns serial console lines that start with SOH (0x01) into a boot keyboard and an
# absolute pointer. The kernel takes those lines out before the console tty sees them, so a getty
# on the same port never gets them. This script writes them for you:
#
#   pdserialhid.py type 'hello world'       type text with a US layout, shifted characters included
#   pdserialhid.py key enter                 press one key by name
#   pdserialhid.py key cmd+q                 a chord: modifiers joined with +
#   pdserialhid.py move 960 540 1920x1080    put the pointer at a screen pixel
#   pdserialhid.py click 960 540 1920x1080   move there and click (add --right for the right button)
#   pdserialhid.py raw 'k 0 40'              send one line as is (SOH and newline are added)
#
# Several actions can follow each other in one run: pdserialhid.py type user key tab type pass key enter
#
# The port stays open for the whole run. Opening and closing it for each line, as a shell
# redirection does, toggles DTR every time, and some boards see that as line noise.

import argparse
import os
import sys
import termios
import time

# HID usage page 7 (keyboard) codes
NAMED = {
    "enter": 40, "return": 40, "esc": 41, "escape": 41, "backspace": 42, "tab": 43, "space": 44,
    "capslock": 57, "f1": 58, "f2": 59, "f3": 60, "f4": 61, "f5": 62, "f6": 63, "f7": 64, "f8": 65,
    "f9": 66, "f10": 67, "f11": 68, "f12": 69, "insert": 73, "home": 74, "pageup": 75, "delete": 76,
    "end": 77, "pagedown": 78, "right": 79, "left": 80, "down": 81, "up": 82,
}
MODS = {"ctrl": 0x01, "control": 0x01, "shift": 0x02, "alt": 0x04, "option": 0x04, "cmd": 0x08,
        "command": 0x08, "gui": 0x08, "super": 0x08}
SHIFT = 0x02

UNSHIFTED = {"-": 45, "=": 46, "[": 47, "]": 48, "\\": 49, ";": 51, "'": 52, "`": 53, ",": 54,
             ".": 55, "/": 56, " ": 44, "\n": 40, "\t": 43}
SHIFTED = {"!": 30, "@": 31, "#": 32, "$": 33, "%": 34, "^": 35, "&": 36, "*": 37, "(": 38, ")": 39,
           "_": 45, "+": 46, "{": 47, "}": 48, "|": 49, ":": 51, "\"": 52, "~": 53, "<": 54, ">": 55,
           "?": 56}


def char_usage(c):
    """Return (modifiers, usage) for one character, or raise ValueError."""
    if "a" <= c <= "z":
        return 0, 4 + ord(c) - ord("a")
    if "A" <= c <= "Z":
        return SHIFT, 4 + ord(c) - ord("A")
    if "1" <= c <= "9":
        return 0, 30 + ord(c) - ord("1")
    if c == "0":
        return 0, 39
    if c in UNSHIFTED:
        return 0, UNSHIFTED[c]
    if c in SHIFTED:
        return SHIFT, SHIFTED[c]
    raise ValueError("no US layout key for %r" % c)


def chord_usage(spec):
    """Parse 'cmd+shift+q' or 'enter' into (modifiers, usage). usage 0 means modifiers alone."""
    mods, usage = 0, 0
    for part in spec.lower().split("+"):
        if part in MODS:
            mods |= MODS[part]
        elif part in NAMED:
            usage = NAMED[part]
        elif len(part) == 1:
            m, usage = char_usage(part)
            mods |= m
        elif part.isdigit():
            usage = int(part)
        else:
            raise ValueError("unknown key %r" % part)
    return mods, usage


class Port:
    def __init__(self, path, baud, byte_delay):
        self.fd = os.open(path, os.O_WRONLY | os.O_NOCTTY)
        attrs = termios.tcgetattr(self.fd)
        speed = getattr(termios, "B%d" % baud)
        attrs[0] = 0                                          # iflag
        attrs[1] = 0                                          # oflag: no newline translation
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag: 8N1, no HUPCL
        attrs[3] = 0                                          # lflag
        attrs[4] = attrs[5] = speed
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        self.byte_delay = byte_delay

    def line(self, text):
        # a NUL first: some UARTs (the J5005 after a display hotplug) drop the first byte after a pause,
        # and losing the SOH would send the whole line to the console as text. The filter ignores the NUL
        data = b"\x00\x01" + text.encode("ascii") + b"\n"
        if self.byte_delay > 0:
            for b in data:
                os.write(self.fd, bytes([b]))
                time.sleep(self.byte_delay)
        else:
            os.write(self.fd, data)
        termios.tcdrain(self.fd)

    def close(self):
        os.close(self.fd)


class HID:
    def __init__(self, port, hold, gap):
        self.port, self.hold, self.gap = port, hold, gap

    def press(self, mods, usage):
        # modifiers go down on their own first, as a real keyboard reports them
        if mods:
            self.port.line("k %d" % mods)
            time.sleep(self.hold / 2)
        self.port.line("k %d %d" % (mods, usage) if usage else "k %d" % mods)
        time.sleep(self.hold)
        if mods and usage:
            self.port.line("k %d" % mods)
            time.sleep(self.hold / 2)
        self.port.line("k 0")
        time.sleep(self.gap)

    def type(self, text):
        for c in text:
            self.press(*char_usage(c))

    def pointer(self, x, y, size, buttons):
        w, h = size
        ax = min(32767, max(0, round(x * 32767 / max(1, w - 1))))
        ay = min(32767, max(0, round(y * 32767 / max(1, h - 1))))
        self.port.line("m %d %d %d" % (ax, ay, buttons))


def parse_size(s):
    w, h = s.lower().split("x")
    return int(w), int(h)


def main():
    ap = argparse.ArgumentParser(description="Send keyboard and pointer input to PDSerialHID over a serial console.")
    ap.add_argument("--port", default=os.environ.get("PDSERIALHID_PORT", "/dev/ttyUSB0"))
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--byte-delay", type=float, default=0.002, help="seconds between bytes, for UARTs without a FIFO")
    ap.add_argument("--hold", type=float, default=0.08, help="seconds a key is held down")
    ap.add_argument("--gap", type=float, default=0.15, help="seconds between keys")
    ap.add_argument("--right", action="store_true", help="click with the right button")
    ap.add_argument("actions", nargs="+", help="type TEXT | key CHORD | move X Y WxH | click X Y WxH | raw LINE | wait SECONDS")
    a = ap.parse_args()

    port = Port(a.port, a.baud, a.byte_delay)
    hid = HID(port, a.hold, a.gap)
    args = list(a.actions)
    try:
        while args:
            verb = args.pop(0)
            if verb == "type":
                hid.type(args.pop(0))
            elif verb == "key":
                hid.press(*chord_usage(args.pop(0)))
            elif verb in ("move", "click"):
                x, y, size = float(args.pop(0)), float(args.pop(0)), parse_size(args.pop(0))
                hid.pointer(x, y, size, 0)
                if verb == "click":
                    time.sleep(0.05)
                    hid.pointer(x, y, size, 2 if a.right else 1)
                    time.sleep(0.08)
                    hid.pointer(x, y, size, 0)
                time.sleep(a.gap)
            elif verb == "raw":
                port.line(args.pop(0))
            elif verb == "wait":
                time.sleep(float(args.pop(0)))
            else:
                ap.error("unknown action %r" % verb)
    except (IndexError, ValueError) as e:
        sys.exit("pdserialhid: %s" % e)
    finally:
        port.close()


if __name__ == "__main__":
    main()
