#!/usr/bin/env python3
# mkclips.py - makes the test clips of pdiristest with ffmpeg: clips/*.pdclip
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

import os, struct, subprocess, sys, tempfile, zlib

X264 = ["-c:v", "libx264", "-crf", "30", "-g", "30", "-x264-params", "aud=1"]
X265 = ["-c:v", "libx265", "-crf", "30", "-g", "30", "-x265-params", "aud=1:log-level=error"]
VPX = ["-c:v", "libvpx-vp9", "-profile:v", "0", "-b:v", "0", "-crf", "40", "-g", "30", "-deadline", "good", "-cpu-used", "4"]

CLIPS = [
    # name, codec, segments: (width, height, frames, encoder arguments). More than one segment is a
    # change of picture size in mid-stream, each segment starting with its own parameter sets
    ("h264_640x360_baseline", 1, [(640, 360, 30, X264 + ["-profile:v", "baseline"])]),
    ("h264_1280x720_main_b", 1, [(1280, 720, 30, X264 + ["-profile:v", "main", "-bf", "2"])]),
    ("h264_1920x1080_high_b", 1, [(1920, 1080, 30, X264 + ["-profile:v", "high", "-bf", "2"])]),
    ("hevc_1280x720_main", 2, [(1280, 720, 30, X265 + ["-profile:v", "main"])]),
    ("hevc_1920x1080_main", 2, [(1920, 1080, 30, X265 + ["-profile:v", "main"])]),
    ("vp9_1280x720_p0", 3, [(1280, 720, 30, VPX)]),
    ("vp9_1920x1080_p0", 3, [(1920, 1080, 30, VPX)]),
    # spec 6.7: H.264 at 128x128 ended in a firmware failure on the test equipment. pdiristest uses it
    # to force one and check the restart of spec 6.7.1
    ("h264_128x128_baseline", 1, [(128, 128, 8, X264 + ["-profile:v", "baseline"])]),
    # the recipe of the run3 stream that failed (a test input, given by the coordinator): no access
    # unit delimiters, so units are cut where a slice starts a picture
    ("h264_128x128_ultrafast_g4", 1, [(128, 128, 8, ["-c:v", "libx264", "-preset", "ultrafast", "-g", "4"])]),
    ("h264_reschange_640x360_1280x720", 1, [(640, 360, 15, X264 + ["-profile:v", "main", "-bf", "0"]),
                                            (1280, 720, 15, X264 + ["-profile:v", "main", "-bf", "0"])]),
    # portrait: taller than the 1088 of the decoder's short side, within it either way up
    ("h264_720x1280_portrait", 1, [(720, 1280, 15, X264 + ["-profile:v", "main", "-bf", "0"])]),
    # odd width and height (4:2:0 H.264 and HEVC cannot code them): the last chroma row and column
    # cover a single luma row and column
    ("vp9_641x361_odd", 3, [(641, 361, 15, VPX)]),
]


def run(args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout


def split_annexb(data, nal_type, aud, params, is_vcl, first_slice=None):
    """Access units of an Annex B stream: a unit ends before an access unit delimiter or a
    parameter set (params) once it holds a slice (is_vcl). The first packet of an mp4 carries its
    parameter sets ahead of its delimiter, or without one. nal_type gives a NAL's type from its
    first header byte."""
    cuts = [0]
    i = 0
    vcl = False
    while True:
        i = data.find(b"\x00\x00\x01", i)
        if i < 0 or i + 3 >= len(data):
            break
        t = nal_type(data[i + 3])
        starts = first_slice is not None and is_vcl(t) and first_slice(data, i + 3)
        if vcl and (t == aud or t == params or starts):
            cuts.append(i - 1 if i > 0 and data[i - 1] == 0 else i)
            vcl = False
        vcl = vcl or is_vcl(t)
        i += 3
    cuts.append(len(data))
    return [data[cuts[k]:cuts[k + 1]] for k in range(len(cuts) - 1)]


def split_ivf(data):
    if data[:4] != b"DKIF":
        raise SystemExit("not an IVF file")
    at = struct.unpack_from("<H", data, 6)[0]
    units = []
    while at + 12 <= len(data):
        size = struct.unpack_from("<I", data, at)[0]
        units.append(data[at + 12:at + 12 + size])
        at += 12 + size
    return units


def segment(codec, w, h, frames, enc, tmp, k):
    """One encoded segment: its access units with their timestamps (from 0), and the CRC-32 of
    each frame of the software decode, in presentation order."""
    mp4 = os.path.join(tmp, "seg%d.%s" % (k, "webm" if codec == 3 else "mp4"))
    # testsrc2 in its default YUV rounds an odd size down to even, in RGB it keeps it
    src = "testsrc2=size=%dx%d:rate=30" % (w, h) + (",format=rgb24" if (w | h) & 1 else "")
    run(["ffmpeg", "-y", "-f", "lavfi", "-i", src, "-frames:v", str(frames),
         "-pix_fmt", "yuv420p"] + enc + [mp4])
    # the packets' timestamps, in decode order
    lines = run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "packet=pts_time",
                 "-of", "csv=p=0", mp4]).decode().split()
    pts = [int(round(float(x.strip(",")) * 1e9)) for x in lines]
    if codec == 1:
        raw = run(["ffmpeg", "-y", "-i", mp4, "-c", "copy", "-bsf:v", "h264_mp4toannexb", "-f", "h264", "-"])
        # first_mb_in_slice is 0 when the first bit after the header is 1 (ue(v) of 0)
        units = split_annexb(raw, lambda b: b & 0x1f, 9, 7, lambda t: 1 <= t <= 5,
                             lambda d, n: n + 1 < len(d) and (d[n + 1] & 0x80) != 0)
    elif codec == 2:
        raw = run(["ffmpeg", "-y", "-i", mp4, "-c", "copy", "-bsf:v", "hevc_mp4toannexb", "-f", "hevc", "-"])
        units = split_annexb(raw, lambda b: (b >> 1) & 0x3f, 35, 32, lambda t: t < 32)
    else:
        units = split_ivf(run(["ffmpeg", "-y", "-i", mp4, "-c", "copy", "-f", "ivf", "-"]))
    if len(units) != len(pts) or len(units) != frames:
        raise SystemExit("segment %dx%d: %d access units, %d packets, %d frames" % (w, h, len(units), len(pts), frames))
    nv12 = run(["ffmpeg", "-y", "-i", mp4, "-f", "rawvideo", "-pix_fmt", "nv12", "-"])
    size = w * h + ((w + 1) // 2 * 2) * ((h + 1) // 2)
    if len(nv12) != size * frames:
        raise SystemExit("segment %dx%d: decoded %d bytes, expected %d" % (w, h, len(nv12), size * frames))
    crcs = [zlib.crc32(nv12[f * size:(f + 1) * size]) & 0xffffffff for f in range(frames)]
    return units, pts, crcs


def make(name, codec, segments, out_dir):
    units, pts, frames = [], [], []
    offset = 0
    with tempfile.TemporaryDirectory() as tmp:
        for k, (w, h, n, enc) in enumerate(segments):
            u, p, c = segment(codec, w, h, n, enc, tmp, k)
            units += u
            pts += [x + offset for x in p]
            frames += [(x + offset, crc, w, h) for x, crc in zip(sorted(p), c)]
            offset += n * 1000000000 // 30 + 1
    w0, h0 = segments[0][0], segments[0][1]
    out = struct.pack("<4s7I", b"PDCL", 2, codec, w0, h0, len(units), len(frames), 0)
    for p, u in zip(pts, units):
        out += struct.pack("<qI", p, len(u)) + u
    for p, c, w, h in frames:
        out += struct.pack("<qIII", p, c, w, h)
    path = os.path.join(out_dir, name + ".pdclip")
    open(path, "wb").write(out)
    print("%s: %d access units, %d frames, %d bytes, first unit %d bytes" % (path, len(units), len(frames), len(out),
                                                                           len(units[0])))


# Run from this directory, with ffmpeg and ffprobe built with libx264, libx265 and libvpx-vp9. Each
# clip is ffmpeg's testsrc2 encoded here, with the CRC-32 of every frame of ffmpeg's own software
# decode: nothing comes from anywhere else. The file format is in pdclip.h
if __name__ == "__main__":
    out_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "clips")
    os.makedirs(out_dir, exist_ok=True)
    for clip in CLIPS:
        if len(sys.argv) < 2 or clip[0] in sys.argv[1:]:
            make(*clip, out_dir)
