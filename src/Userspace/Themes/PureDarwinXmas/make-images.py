# make-images.py - draws the bevelled parts of the PureDarwin Xmas theme
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   python3 make-images.py "<theme>/Images"
#
# Square parts lit from the top left: a light edge above and left, a dark one below and
# right, stretched by the theme's insets. The output is committed, run it again after a
# change here.
import os, sys
from PIL import Image, ImageDraw

FACE = (170, 170, 170, 255)
WHITE = (255, 255, 255, 255)
LIGHT = (220, 220, 220, 255)
DARK = (85, 85, 85, 255)
BLACK = (0, 0, 0, 255)
CLEAR = (0, 0, 0, 0)
# the same shapes in a dark grey for the dark appearance
DFACE = (58, 58, 58, 255)
DHIGH = (120, 120, 120, 255)
DLIGHT = (86, 86, 86, 255)
DDARK = (28, 28, 28, 255)
# the theme's accent, for the button Return presses
RED = (158, 18, 38, 255)


def bevel(size, face=FACE, outer=(WHITE, BLACK), inner=None, sunken=False):
    """a face with one or two rings of edges, each ring (light, dark)"""
    w, h = size
    img = Image.new("RGBA", size, face)
    d = ImageDraw.Draw(img)
    for i, (hi, lo) in enumerate([outer] + ([inner] if inner else [])):
        if sunken:
            hi, lo = lo, hi
        d.line([(i, h - 1 - i), (i, i), (w - 1 - i, i)], fill=hi)
        d.line([(i + 1, h - 1 - i), (w - 1 - i, h - 1 - i), (w - 1 - i, i + 1)], fill=lo)
    return img


def framed(size, face=FACE, inner=(WHITE, DARK)):
    """a black outline round a raised face, the menu panel"""
    img = bevel(size, face, outer=(BLACK, BLACK), inner=inner)
    return img


def flat(size, colour):
    return Image.new("RGBA", size, colour)


def button(glyph, sunken=False):
    s = 16
    img = bevel((s, s), outer=(WHITE, BLACK), inner=(LIGHT, DARK), sunken=sunken)
    d = ImageDraw.Draw(img)
    o = 1 if sunken else 0
    if glyph == "close":
        # two crossed strokes, two pixels wide
        d.line([(4 + o, 4 + o), (10 + o, 10 + o)], fill=BLACK, width=2)
        d.line([(4 + o, 10 + o), (10 + o, 4 + o)], fill=BLACK, width=2)
    elif glyph == "mini":
        # a small window, its title bar the thick top edge
        d.rectangle([4 + o, 5 + o, 11 + o, 11 + o], outline=BLACK)
        d.line([(4 + o, 6 + o), (11 + o, 6 + o)], fill=BLACK)
    elif glyph == "zoom":
        d.rectangle([4 + o, 4 + o, 11 + o, 11 + o], outline=BLACK)
    return img


def title_bar(face, hi):
    img = flat((4, 4), face)
    d = ImageDraw.Draw(img)
    d.line([(0, 3), (0, 0), (3, 0)], fill=hi)
    d.line([(1, 3), (3, 3), (3, 1)], fill=BLACK)
    return img


def resize_bar(h=7, grab=False, w=4):
    """black above and below, a white line under the top one, dark over the bottom one"""
    img = flat((w, h), FACE)
    d = ImageDraw.Draw(img)
    d.line([(0, 0), (w - 1, 0)], fill=BLACK)
    d.line([(0, 1), (w - 1, 1)], fill=WHITE)
    d.line([(0, h - 2), (w - 1, h - 2)], fill=DARK)
    d.line([(0, h - 1), (w - 1, h - 1)], fill=BLACK)
    if grab:
        # a groove at each end: black then white on the left, dark then black on the right
        d.line([(0, 1), (0, h - 1)], fill=BLACK)
        d.line([(1, 1), (1, h - 2)], fill=WHITE)
        d.line([(w - 2, 1), (w - 2, h - 2)], fill=DARK)
        d.line([(w - 1, 0), (w - 1, h - 1)], fill=BLACK)
    return img


def arrow(selected=False):
    """a small embossed triangle pointing right"""
    img = flat((7, 9), CLEAR)
    d = ImageDraw.Draw(img)
    d.polygon([(0, 0), (6, 4), (0, 8)], fill=(90, 90, 90, 255) if not selected else (60, 60, 60, 255))
    d.line([(0, 0), (0, 8)], fill=WHITE)
    d.line([(0, 0), (6, 4)], fill=WHITE)
    d.line([(0, 8), (6, 4)], fill=BLACK)
    return img


def separator(dark=DARK, light=WHITE):
    img = flat((4, 2), dark)
    ImageDraw.Draw(img).line([(0, 1), (3, 1)], fill=light)
    return img


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        if f.endswith(".png"):
            os.remove(os.path.join(out, f))
    white = flat((4, 4), WHITE)
    parts = {
        # menus: a black edged grey panel, a white selection, black titles
        "menuPanel": framed((8, 8)),
        "menuPanelSelection": white,
        "menuWindowBackground": framed((8, 8)),
        "menuSelection": white,
        "menuTitle": title_bar(BLACK, (85, 85, 85, 255)),
        "menuSubmenuArrow": arrow(),
        "menuSubmenuArrow.selected": arrow(True),
        "menuSeparator": separator(),
        "menuBarBackground": bevel((8, 8), outer=(WHITE, DARK)),
        "systemMenuBarBackground": bevel((8, 8), outer=(WHITE, DARK)),
        "menuBarItemSelected": white,
        "systemMenuBarItemSelected": white,
        "menuBarPanel": framed((8, 8)),
        "menuBarPanelSelection": white,
        # controls
        "pushButton": bevel((8, 8), outer=(WHITE, BLACK), inner=(LIGHT, DARK)),
        "pushButton.pressed": bevel((8, 8), (150, 150, 150, 255), outer=(WHITE, BLACK), inner=(LIGHT, DARK), sunken=True),
        "pushButtonNormal": bevel((8, 8), outer=(WHITE, BLACK), inner=(LIGHT, DARK)),
        "pushButtonPressed": bevel((8, 8), (150, 150, 150, 255), outer=(WHITE, BLACK), inner=(LIGHT, DARK), sunken=True),
        "pushButtonHighlighted": bevel((8, 8), (190, 190, 190, 255), outer=(WHITE, BLACK), inner=(LIGHT, DARK)),
        "scrollerTrack": flat((4, 4), (120, 120, 120, 255)),
        "scrollBarTrack": flat((4, 4), (120, 120, 120, 255)),
        "scrollerKnob": bevel((8, 8), outer=(WHITE, BLACK)),
        "scrollBarKnob": bevel((8, 8), outer=(WHITE, BLACK)),
        "tableViewHeader": bevel((8, 8), outer=(WHITE, DARK)),
        "tableHeader": bevel((8, 8), outer=(WHITE, DARK)),
        # the Dock: no bar of its own, a 64 point bevelled tile behind each icon
        "dockBackground": flat((1, 1), CLEAR),
        "dockTile": bevel((64, 64), outer=(WHITE, BLACK), inner=(LIGHT, DARK)),
        # windows
        "titleBar": title_bar(BLACK, (85, 85, 85, 255)),
        "titleBar.inactive": title_bar((51, 51, 51, 255), (110, 110, 110, 255)),
        "windowResizeBar": resize_bar(),
        "windowResizeGrab": resize_bar(grab=True, w=8),
        "windowMinimize": button("mini"),
        "windowMinimize.hover": button("mini", sunken=True),
        "windowMinimize.disabled": button(""),
        "windowClose": button("close"),
        "windowClose.hover": button("close", sunken=True),
        "windowZoom": button("zoom"),
        "windowZoom.hover": button("zoom", sunken=True),
        "windowZoom.disabled": button(""),
    }
    raised = dict(outer=(DHIGH, BLACK), inner=(DLIGHT, DDARK))
    edge = dict(outer=(DHIGH, DDARK))
    default = dict(face=RED, outer=((230, 120, 135, 255), BLACK), inner=((190, 50, 70, 255), (100, 8, 22, 255)))
    parts.update({
        "pushButton.default": bevel((8, 8), **default),
        "pushButton.default.pressed": bevel((8, 8), sunken=True, **default),
        "pushButton.dark": bevel((8, 8), DFACE, **raised),
        "pushButton.pressed.dark": bevel((8, 8), (44, 44, 44, 255), sunken=True, **raised),
        "scrollerTrack.dark": flat((4, 4), (36, 36, 36, 255)),
        "scrollBarTrack.dark": flat((4, 4), (36, 36, 36, 255)),
        "scrollerKnob.dark": bevel((8, 8), (90, 90, 90, 255), outer=(DHIGH, BLACK)),
        "scrollBarKnob.dark": bevel((8, 8), (90, 90, 90, 255), outer=(DHIGH, BLACK)),
        "tableViewHeader.dark": bevel((8, 8), DFACE, **edge),
        "tableHeader.dark": bevel((8, 8), DFACE, **edge),
        "menuPanel.dark": framed((8, 8), DFACE, (DHIGH, DDARK)),
        "menuBarPanel.dark": framed((8, 8), DFACE, (DHIGH, DDARK)),
        "menuSeparator.dark": separator(DDARK, DHIGH),
        "menuSubmenuArrow.dark": arrow(True),
        "menuBarBackground.dark": bevel((8, 8), DFACE, **edge),
        "systemMenuBarBackground.dark": bevel((8, 8), DFACE, **edge),
        "menuBarItemSelected.dark": flat((4, 4), (100, 100, 100, 255)),
        "systemMenuBarItemSelected.dark": flat((4, 4), (100, 100, 100, 255)),
        "dockTile.dark": bevel((64, 64), DFACE, **raised),
    })
    for name, img in parts.items():
        img.save(os.path.join(out, name + ".png"), optimize=True)


main()
