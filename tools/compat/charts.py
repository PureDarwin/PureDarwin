# charts.py - plain static SVG charts for site.py, no scripts, readable as they are
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import html

STATUS_COLOURS = {"ok": "#2e9d4f", "works": "#3fae5f", "launches": "#7cc68f", "no-window": "#e0b84c", "hang": "#d79a3a", "exited": "#c9a227",
                  "exception": "#d9534f", "crashed": "#b52b27", "dyld-error": "#8e1b18", "install-failed": "#7a6f9b",
                  "fetch-failed": "#999", "skipped": "#ccc"}
LINE = "#0d6efd"


def e(x):
    return html.escape(str(x))


def _frame(w, h, body, title):
    return (f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width='100%' style='max-width:{w}px' role=img "
            f"aria-label='{e(title)}' font-family='sans-serif' font-size='11'><title>{e(title)}</title>"
            f"<style>.ax{{stroke:#999;stroke-width:1}}.gl{{stroke:#ddd;stroke-width:1}}text{{fill:#6f6f6f}}"
            f"@media (prefers-color-scheme:dark){{.gl{{stroke:#333}}text{{fill:#8e8e93}}}}</style>{body}</svg>")


def _yticks(top):
    if top <= 0:
        return [0]
    step = 10 ** max(len(str(int(top))) - 1, 0)
    while top / step > 6:
        step *= 2
    return list(range(0, int(top) + step, step))


def stacked_bars(points, statuses, title, w=900, h=260):
    """points: [(label, href, tooltip, {status: n})], one bar per commit, statuses stacked bottom up best first."""
    L, R, T, B = 40, 10, 10, 40
    top = max([sum(c.values()) for _, _, _, c in points] + [1])
    ticks = _yticks(top)
    top = ticks[-1] or 1
    pw, ph = w - L - R, h - T - B
    bw = pw / max(len(points), 1)
    out = []
    for t in ticks:
        y = T + ph - ph * t / top
        out.append(f"<line class=gl x1={L} x2={w - R} y1={y:.1f} y2={y:.1f} /><text x={L - 4} y={y + 4:.1f} text-anchor=end>{t}</text>")
    for i, (label, href, tip, counts) in enumerate(points):
        x, y = L + i * bw + bw * 0.15, T + ph
        parts = []
        for s in statuses:
            n = counts.get(s, 0)
            if not n:
                continue
            hh = ph * n / top
            y -= hh
            parts.append(f"<rect x={x:.1f} y={y:.1f} width={bw * 0.7:.1f} height={hh:.1f} fill='{STATUS_COLOURS.get(s, '#888')}'>"
                         f"<title>{e(label)}: {n} {e(s)}</title></rect>")
        out.append(f"<a href='{e(href)}'><title>{e(tip)}</title>{''.join(parts)}</a>")
        if len(points) <= 20 or i % max(len(points) // 10, 1) == 0:
            out.append(f"<text x={x + bw * 0.35:.1f} y={h - B + 14} text-anchor=middle>{e(label)}</text>")
    out.append(f"<line class=ax x1={L} x2={w - R} y1={T + ph} y2={T + ph} />")
    lx = L
    for s in statuses:
        out.append(f"<rect x={lx} y={h - 14} width=10 height=10 fill='{STATUS_COLOURS.get(s, '#888')}' /><text x={lx + 13} y={h - 5}>{e(s)}</text>")
        lx += 13 + 7 * len(s) + 14
    return _frame(w, h, "".join(out), title)


def line(points, title, w=900, h=220, colour=LINE):
    """points: [(label, href, tooltip, value or None)], a gap where the value is None."""
    L, R, T, B = 50, 10, 10, 28
    vals = [v for *_, v in points if v is not None]
    ticks = _yticks(max(vals + [1]))
    top = ticks[-1] or 1
    pw, ph = w - L - R, h - T - B
    step = pw / max(len(points) - 1, 1)
    out = []
    for t in ticks:
        y = T + ph - ph * t / top
        out.append(f"<line class=gl x1={L} x2={w - R} y1={y:.1f} y2={y:.1f} /><text x={L - 4} y={y + 4:.1f} text-anchor=end>{t}</text>")
    xy = [(L + i * step if len(points) > 1 else L + pw / 2, None if v is None else T + ph - ph * v / top) for i, (*_, v) in enumerate(points)]
    seg = []
    for x, y in xy + [(0, None)]:
        if y is None:
            if len(seg) > 1:
                out.append(f"<polyline fill=none stroke='{colour}' stroke-width=2 points='{' '.join(f'{a:.1f},{b:.1f}' for a, b in seg)}' />")
            seg = []
        else:
            seg.append((x, y))
    for i, ((label, href, tip, v), (x, y)) in enumerate(zip(points, xy)):
        if y is not None:
            out.append(f"<a href='{e(href)}'><circle cx={x:.1f} cy={y:.1f} r=4 fill='{colour}'><title>{e(tip)}</title></circle></a>")
        if len(points) <= 20 or i % max(len(points) // 10, 1) == 0:
            out.append(f"<text x={x:.1f} y={h - 8} text-anchor=middle>{e(label)}</text>")
    out.append(f"<line class=ax x1={L} x2={w - R} y1={T + ph} y2={T + ph} />")
    return _frame(w, h, "".join(out), title)


def sparkline(values, title, w=160, h=28):
    vals = [v for v in values if v is not None]
    if not vals:
        return ""
    top = max(vals) or 1
    step = (w - 4) / max(len(values) - 1, 1)
    pts = " ".join(f"{2 + i * step:.1f},{h - 2 - (h - 4) * v / top:.1f}" for i, v in enumerate(values) if v is not None)
    return (f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width={w} height={h} role=img aria-label='{e(title)}'>"
            f"<title>{e(title)}</title><polyline fill=none stroke='{LINE}' stroke-width=1.5 points='{pts}' /></svg>")


def status_strip(points, title, w=900, h=40):
    """points: [(label, href, tooltip, status or None)], a coloured cell per commit."""
    cw = (w - 20) / max(len(points), 1)
    out = []
    for i, (label, href, tip, s) in enumerate(points):
        fill = STATUS_COLOURS.get(s, "none") if s else "none"
        out.append(f"<a href='{e(href)}'><rect x={10 + i * cw:.1f} y=4 width={max(cw - 2, 1):.1f} height=20 fill='{fill}' "
                   f"stroke='#bbb'><title>{e(tip)}</title></rect></a>")
    out.append(f"<text x=10 y={h - 2}>{e(points[0][0]) if points else ''}</text>"
               f"<text x={w - 10} y={h - 2} text-anchor=end>{e(points[-1][0]) if points else ''}</text>")
    return _frame(w, h, "".join(out), title)
