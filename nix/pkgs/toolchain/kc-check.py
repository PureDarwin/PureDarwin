# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
# kc-check: fails when two segments of a kernel collection overlap in memory, e.g. when the
# kexts below the kernel outgrow their window and run into the kernel's __TEXT
import struct
import sys

LC_SEGMENT_64 = 0x19

def segments(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, _, _, _, ncmds, _, _, _ = struct.unpack_from("<IiiIIIII", data, 0)
    if magic != 0xfeedfacf:
        sys.exit("kc-check: %s is not a 64-bit mach-o" % path)
    off = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<II", data, off)
        if cmd == LC_SEGMENT_64:
            name = data[off + 8:off + 24].split(b"\0")[0].decode()
            vmaddr, vmsize = struct.unpack_from("<QQ", data, off + 24)
            if vmsize:
                yield name, vmaddr, vmaddr + vmsize
        off += size

def main(path, window_base=None):
    segs = list(segments(path))
    # the kernel's __TEXT is the highest one, the collection header's sits at the base
    kernel = max((s for s in segs if s[0] == "__TEXT"), key=lambda s: s[1])
    bad = []
    for name, lo, hi in segs:
        if not name.startswith("__PRELINK"):
            continue
        if hi > kernel[1]:
            bad.append("%s 0x%x-0x%x runs 0x%x bytes past the kernel __TEXT at 0x%x"
                       % (name, lo, hi, hi - kernel[1], kernel[1]))
        if window_base is not None and lo < window_base:
            bad.append("%s starts at 0x%x, below the collection base 0x%x" % (name, lo, window_base))
    if bad:
        print("kc-check: the kexts outgrew the window below the kernel:")
        for line in bad:
            print("  " + line)
        print("kc-check: leave out kexts this board does not need (omitKexts) or move the collection base")
        sys.exit(1)
    room = kernel[1] - max(hi for name, lo, hi in segs if name.startswith("__PRELINK"))
    print("kc-check: kexts fit below the kernel with 0x%x bytes to spare" % room)

if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2], 16) if len(sys.argv) > 2 else None)
