# render.py - renders the desktop pictures from gradients.js the way a browser draws render.html
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   python3 render.py gradients.js <outdir> [width height]
#
# CSS semantics: radial-gradient(W% H% at X% Y%) has radii W% of the width and H% of the height,
# linear-gradient(Adeg) runs along the angle over the box's diagonal projection, stops are
# interpolated with premultiplied alpha, and the first layer is drawn on top.
import json, math, os, re, sys
import numpy as np
from PIL import Image


def colour(c):
    if c == "transparent":
        return (0.0, 0.0, 0.0, 0.0)
    if c.startswith("#"):
        return tuple(int(c[i:i + 2], 16) / 255 for i in (1, 3, 5)) + (1.0,)
    m = re.fullmatch(r"rgba\(([^)]*)\)", c.replace(" ", ""))
    r, g, b, a = (float(v) for v in m.group(1).split(","))
    return (r / 255, g / 255, b / 255, a)


def ramp(t, stops):
    """premultiplied RGBA of a gradient at positions t (0..1 along the gradient ray)"""
    pos = np.array([p / 100 for _, p in stops])
    cols = np.array([colour(c) for c, _ in stops])
    pre = np.concatenate([cols[:, :3] * cols[:, 3:4], cols[:, 3:4]], axis=1)
    out = np.empty(t.shape + (4,), np.float64)
    for ch in range(4):
        out[..., ch] = np.interp(t, pos, pre[:, ch])
    return out


def render(layers, w, h):
    y, x = np.mgrid[0:h, 0:w].astype(np.float64) + 0.5
    acc = np.zeros((h, w, 4))
    for l in reversed(layers):
        if "radial" in l:
            rx, ry = l["radial"][0] / 100 * w, l["radial"][1] / 100 * h
            cx, cy = l["at"][0] / 100 * w, l["at"][1] / 100 * h
            t = np.sqrt(((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2)
        else:
            a = math.radians(l["linear"])
            dx, dy = math.sin(a), -math.cos(a)
            length = abs(w * dx) + abs(h * dy)
            t = ((x - w / 2) * dx + (y - h / 2) * dy) / length + 0.5
        src = ramp(t, l["stops"])
        acc = src + acc * (1 - src[..., 3:4])
    rgb = np.clip(acc[..., :3], 0, 1)
    return Image.fromarray(np.round(rgb * 255).astype(np.uint8), "RGB")


def main():
    text = open(sys.argv[1]).read()
    data = json.loads(text[text.index("{"):text.rindex("}") + 1])
    out = sys.argv[2]
    w, h = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) > 4 else (2560, 1600)
    os.makedirs(out, exist_ok=True)
    for name, layers in data.items():
        render(layers, w, h).save(os.path.join(out, name + ".jpg"), quality=92, optimize=True)


if __name__ == "__main__":
    main()
