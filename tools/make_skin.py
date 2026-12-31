#!/usr/bin/env python3
"""Curvez skin: writes Plugin Skins (TUI.json, Q-Links.json, every PNG), plus screen previews.

Ten pages on six function keys:  RACK | TIME / VOLUME | FILTER / DRIVE | CRUSH / NOISE | PAN / WIDTH | BENT

    RACK                                                   a shaper's page
    Speed  | eight tiles in the order  | Time   Crush  Low Split      Curve  | its curve, drawn | its own  Depth  Env
    Depth  | of the chain, a swap key  | Drive  Volume High Split     Length | with a finger    | four     Mix    Attack
    Mix    | between every two         | Noise  Pan    Level          Shift  |                  |          Band   Release
    Output |                           | Filter Width  Engage         Smooth | six pen keys     |          Run    its fifth

Every knob is a real parameter; the Q-Links are vertical columns of four in the same places on every page.

How the curve window works: 64 film-strip pictures (one per column) bound to display parameters the plugin writes, an XYPad
whose puck is the playhead, and a clear XYPad on top that takes the finger (two pen parameters per shaper).
The tiles: each place shows one of eight buttons, chosen by the place's parameter (IndexedEnabling), and each button is the
On switch of its shaper.

Art (0.3.0, owner 2026-12-30): a rendered slate panel with walnut sides, one titled frame per Q-Link column, raised keys.
tools/panel_paint.py draws the print, tools/render_plates.py bakes it in Blender into tools/plates/ (kept in the project, so
a build needs no Blender); this file cuts the skin from the plates. BENT is the family's circuit board (tools/bent_board.py).

Usage:  make_skin.py <build/params.json> <out skins dir> [--preview <dir>]
"""
import argparse
import json
import math
import os
import shutil
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
from scipy.ndimage import distance_transform_edt, gaussian_filter

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
SDK_TOOLS = os.path.join(os.environ.get("MPC_SDK") or os.path.join(PROJ, "..", ".."), "tools")
sys.path.insert(0, SDK_TOOLS)
from gen_ui import (Obj, obj, dump_json, entry, component_definition, action, knob_filmstrip_data,  # noqa: E402
                    button_data, knob_overlay_data, overlay_component)
sys.path.insert(0, HERE)
import bent_board               # noqa: E402
import bent_spec                # noqa: E402
from knob_indent_line import indent_line_strip  # noqa: E402
import gc_mark                  # noqa: E402  the Greasy.wtf mark

F_SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
F_BLACK = os.path.join(HERE, "fonts", "ArchivoBlack-Regular.ttf")
FONT_NAME = "Titillium Web"
W, H_ = 1280, 628
SS = 3

# ---------------------------------------------------------------------------------------------------- parameters
SHAPERS = ["Time", "Drive", "Noise", "Filter", "Crush", "Volume", "Pan", "Width"]
COMMON = ["On", "Mix", "Curve", "Length", "Shift", "Smooth", "Depth", "Band", "Run", "Env", "Attack", "Release"]
OWN = {"Time": ["Range", "Wow", "Tone", "Spread", "Feedback"], "Drive": ["Style", "Drive", "Grip", "Push", "Tone"],
       "Noise": ["Type", "Level", "Low Cut", "High Cut", "Stereo"], "Filter": ["Type", "Cutoff", "Reso", "Spread", "Res Mod"],
       "Crush": ["Bits", "Rate", "Crunch", "Aim", "Soft"], "Volume": ["Trim", "Squeeze", "Punch", "Body", "Stereo"],
       "Pan": ["Center", "Haas", "Haas Time", "Law", "Trim"], "Width": ["Width", "Mono Below", "Space", "Trim", "Air"]}
PENS = ["Free", "Step", "Fall", "Rise", "Arc", "Clear"]
PARAMS = ["Output", "Speed", "Depth", "Mix", "Low Split", "High Split", "Level", "Engage"]
for _s in SHAPERS:
    PARAMS += ["%s %s" % (_s, f) for f in COMMON + OWN[_s]]
PARAMS += ["Place %d" % i for i in range(1, 9)] + ["Swap %d-%d" % (i, i + 1) for i in range(1, 8)] + ["Pen"]
PARAMS += ["%s Pen %s" % (s, a) for s in SHAPERS for a in "XY"]
PARAMS += ["Loop", "Drift", "Skip", "Step", "Cross", "Leak", "Patch", "Bend"]
PARAMS += ["%s Head %s" % (s, a) for s in SHAPERS for a in "XY"]
PARAMS += ["%s Bar %d" % (s, i + 1) for s in SHAPERS for i in range(64)]
P = {n: i for i, n in enumerate(PARAMS)}
BIPOLAR = {"Output"} | {"%s %s" % (s, f) for s in SHAPERS for f in ("Depth", "Env")} | {
    "Time Tone", "Drive Push", "Drive Tone", "Filter Spread", "Filter Res Mod", "Volume Trim", "Volume Punch", "Volume Body",
    "Pan Center", "Pan Trim", "Width Trim", "Width Air"}
SWITCHES = {"Level", "Engage"}

# (tab name, function key, sub page, key)
PAGES = [("RACK", 0, 0, "RACK"), ("TIME", 1, 0, "Time"), ("VOLUME", 1, 1, "Volume"), ("FILTER", 2, 0, "Filter"), ("DRIVE", 2, 1, "Drive"),
         ("CRUSH", 3, 0, "Crush"), ("NOISE", 3, 1, "Noise"), ("PAN", 4, 0, "Pan"), ("WIDTH", 4, 1, "Width")]


def columns(key):
    """The four Q-Link columns of a page: [(label, parameter)] x 4 each."""
    if key == "RACK":
        return [[("Speed", "Speed"), ("Depth", "Depth"), ("Mix", "Mix"), ("Output", "Output")],
                [(s, s + " Mix") for s in SHAPERS[:4]], [(s, s + " Mix") for s in SHAPERS[4:]],
                [("Low Split", "Low Split"), ("High Split", "High Split"), ("Level", "Level"), ("Engage", "Engage")]]
    o = OWN[key]
    cols = [["Curve", "Length", "Shift", "Smooth"], o[:4], ["Depth", "Mix", "Band", "Run"], ["Env", "Attack", "Release", o[4]]]
    return [[(f, "%s %s" % (key, f)) for f in c] for c in cols]


# ------------------------------------------------------------------------------------------------------ geometry
COL_X, COL_W = [46, 848, 977, 1106], 126
CELL_Y, CELL_H, PITCH = 92, 124, 129
KNOB, KNOB_Y, VAL_Y, VAL_H = 64, 57, 90, 30      # inside a cell: the knob's centre, the value window
WX, WW, WY, WH = 188, 640, 98, 360        # the curve window's plot: 64 columns of 10
BARS, BAR_F = 64, 45                      # 45 x 360 = 16200 px: the MPC loads images up to 16384 px. Same as kBarFrames in src/cvz_programs.h
PEN_Y, PEN_H, PEN_W, PEN_P = 510, 104, 100, 108
TILE_W, TILE_H, SWAP_W, TILE_Y = 124, 186, 48, [104, 356]
MIXF, FRAMES = 21, 101
ON_BOX = (930, 9, 1030, 55)
DEFAULT_ORDER = ["Time", "Drive", "Filter", "Crush", "Noise", "Volume", "Pan", "Width"]     # where each tile is baked
PLATES = os.path.join(HERE, "plates")

PANEL = (68, 74, 84)
GOLD = (214, 180, 108)
GLASS = (8, 9, 12)
TINT = {"Time": (94, 186, 178), "Drive": (222, 120, 66), "Noise": (196, 184, 160), "Filter": (104, 152, 220), "Crush": (212, 104, 136),
        "Volume": (224, 178, 86), "Pan": (164, 138, 214), "Width": (134, 184, 108)}


def HD(name):
    return "Parameter %d" % P[name]


def argb(c, a=255):
    return "%02x%02x%02x%02x" % (a, c[0], c[1], c[2])


def qrects():
    return ["%d %d %d %d" % (x, CELL_Y - 3, COL_W, 3 * PITCH + CELL_H + 6) for x in COL_X]


def tile_box(i):
    r, c = divmod(i, 4)
    return WX + c * (TILE_W + SWAP_W), TILE_Y[r], TILE_W, TILE_H


def tile_box4(i):
    x, y, w, h = tile_box(i)
    return x, y, x + w, y + h


def swap_box(i):
    """The key between places i and i+1 (0-based): x0, y0, x1, y1."""
    if i == 3:
        x, y = WX + WW // 2 - 48, TILE_Y[0] + TILE_H + 9
        return x, y, x + 96, y + 48
    x, y, w, h = tile_box(i)
    y += (h - 74) // 2
    return x + w + 2, y, x + w + SWAP_W - 2, y + 74


def swap_touch(i):
    """What a finger gets: at least 48 px each way."""
    x0, y0, x1, y1 = swap_box(i)
    return (x0, y0, x1, y1) if i == 3 else (x0 - 2, y0, x1 + 2, y1)


def pen_box(k):
    x = WX + k * PEN_P
    return x, PEN_Y, x + PEN_W, PEN_Y + PEN_H


def switch_box(par):
    y = CELL_Y + {"Level": 2, "Engage": 3}[par] * PITCH
    return COL_X[3] + 14, y + 34, COL_X[3] + COL_W - 14, y + 126


def key_cut(box):
    """Where a raised key shows on the plate (its top sits a few pixels above its footprint)."""
    return box[0], box[1] - 6, box[2], box[3] - 2


def tile_cut(box):
    return box[0] - 2, box[1] - 6, box[2] + 2, box[3] + 2


# ----------------------------------------------------------------------------------------------------------- art
def font(path, size):
    return ImageFont.truetype(path, int(size))


def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def text(im, xy, s, f, fill, anchor="mm", track=0.0):
    lay = Image.new("RGBA", im.size, tuple(fill[:3]) + (0,))
    d = ImageDraw.Draw(lay)
    wid = sum(d.textlength(c, font=f) for c in s) + track * (len(s) - 1)
    x = xy[0] - (wid / 2 if anchor[0] == "m" else wid if anchor[0] == "r" else 0)
    for c in s:
        d.text((x, xy[1]), c, font=f, fill=tuple(fill) if len(fill) == 4 else tuple(fill) + (255,), anchor="l" + anchor[1])
        x += d.textlength(c, font=f) + track
    im.alpha_composite(lay)


def stack(frames):
    w, h = frames[0].size
    if h * len(frames) > 16384:
        sys.exit("film strip of %d x %d px is taller than the 16384 px the MPC can load" % (len(frames), h))
    s = Image.new("RGBA", (w, h * len(frames)))
    for i, f in enumerate(frames):
        s.paste(f, (0, i * h))
    return s


def rounded(size, box, r, fill, ss=4):
    m = Image.new("L", (size[0] * ss, size[1] * ss), 0)
    ImageDraw.Draw(m).rounded_rectangle([int(b * ss) for b in box], r * ss, fill=255)
    m = m.resize(size, Image.LANCZOS)
    im = Image.new("RGBA", size, tuple(fill[:3]) + (0,))
    im.putalpha(m if len(fill) < 4 else m.point(lambda q: q * fill[3] // 255))
    return im


def glow(size, xy, rad, col, strength=1.0):
    ys, xs = np.mgrid[0:size[1], 0:size[0]].astype(float)
    d = np.hypot(xs - xy[0], ys - xy[1]) / rad
    a = np.clip(np.exp(-(d * 1.5) ** 2) * strength, 0, 1)
    im = np.zeros((size[1], size[0], 4), np.uint8)
    im[..., :3] = col
    im[..., 3] = (a * 255).astype(np.uint8)
    return Image.fromarray(im, "RGBA")


def curve_icon(key, w, h, col, lw=3.0):
    """Each shaper's own little drawing, one line each."""
    s = 4
    im = Image.new("RGBA", (w * s, h * s), col + (0,))
    d = ImageDraw.Draw(im)

    def ln(pts, wid=lw, close=False):
        q = [(a * w * s, b * h * s) for a, b in pts]
        d.line(q + (q[:1] if close else []), fill=col + (255,), width=int(wid * s), joint="curve")
        for a, b in (q[0], q[-1]):
            r = wid * s / 2
            d.ellipse([a - r, b - r, a + r, b + r], fill=col + (255,))
    N = 80
    t = [i / N for i in range(N + 1)]
    if key == "Time":                                          # a clock running back
        ln([(0.5 + 0.40 * h / w * math.sin(a), 0.52 - 0.40 * math.cos(a)) for a in [0.6 + 5.3 * u for u in t]])
        ln([(0.5, 0.28), (0.5, 0.54), (0.5 + 0.19 * h / w, 0.64)])
        a = 0.6
        x, y = 0.5 + 0.40 * h / w * math.sin(a), 0.52 - 0.40 * math.cos(a)
        ln([(x + 0.02, y - 0.17), (x - 0.02, y + 0.01), (x + 0.15 * h / w + 0.03, y + 0.05)])
    elif key == "Drive":
        ln([(u, 0.5 - 0.40 * math.tanh(4.2 * math.sin(2 * math.pi * u))) for u in t])
    elif key == "Noise":
        r = np.random.default_rng(5)
        ln([(i / 22, 0.5 + 0.42 * float(r.uniform(-1, 1)) * (0.35 if i in (0, 22) else 1)) for i in range(23)], lw * 0.8)
    elif key == "Filter":
        ln([(0.0, 0.50)] + [(u, 0.50 - 0.36 * math.exp(-((u - 0.60) / 0.10) ** 2) + (0.42 * max(0, (u - 0.62) / 0.38) ** 0.7 if u > 0.62 else 0)) for u in t[1:]])
    elif key == "Crush":
        v = [0.5 - 0.40 * math.sin(2 * math.pi * (i + 0.5) / 10) for i in range(10)]
        pts = []
        for i in range(10):
            pts += [(i / 10, v[i]), ((i + 1) / 10, v[i])]
        ln(pts)
    elif key == "Volume":
        for k in range(2):
            ln([(k / 2 + u / 2, 0.90 - 0.78 * (1 - math.exp(-4 * u))) for u in t])
        ln([(0.5, 0.12 + 0.02), (0.5, 0.90)])
    elif key == "Pan":
        ln([(0.06, 0.5), (0.94, 0.5)])
        for sgn in (-1, 1):
            e = 0.5 + sgn * 0.44
            ln([(e - sgn * 0.13, 0.24), (e, 0.5), (e - sgn * 0.13, 0.76)])
        r = 0.13 * h * s
        d.ellipse([0.36 * w * s - r, 0.5 * h * s - r, 0.36 * w * s + r, 0.5 * h * s + r], fill=col + (255,))
    else:
        for sgn in (-1, 1):
            for k in range(3):
                g = 0.10 + 0.15 * k
                ln([(0.5 + sgn * (g + 0.06 * math.cos(b)), 0.5 + (0.16 + 0.12 * k) * math.sin(b)) for b in [-1.2 + 2.4 * u for u in t]])
    return im.resize((w, h), Image.LANCZOS)


def mix_bar(key):
    """Under the picture of a tile: how much of the effect is mixed in."""
    w, h = 100, 24
    out = []
    for k in range(MIXF):
        im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        im.alpha_composite(rounded((w, h), (0, 8, w, 17), 4, (13, 13, 15)))
        if k:
            im.alpha_composite(rounded((w, h), (1.5, 9.5, 1.5 + max(6, (w - 3) * k / (MIXF - 1)), 15.5), 3, TINT[key]))
        out.append(im)
    return stack(out)


def bar_strip(key):
    """One column of the curve at BAR_F heights: a glowing edge on top of a fading body; the grid shows through."""
    tint = np.array(TINT[key]) / 255.0
    w = WW // BARS
    out = []
    ys = np.arange(WH * 2)[:, None].repeat(w * 2, 1) / 2 + 0.25
    xs = np.arange(w * 2)[None, :].repeat(WH * 2, 0) / 2 + 0.25
    for k in range(BAR_F):
        top = (WH - 4) * (1 - k / (BAR_F - 1))
        inb = np.clip((ys - top) * 2 + 0.5, 0, 1)
        body = inb * (0.62 - 0.40 * np.clip((ys - top) / WH, 0, 1))
        body *= np.where((xs < 0.6) | (xs > w - 0.6), 0.72, 1.0)
        cap = np.clip((ys - top) * 2 + 0.5, 0, 1) * np.clip((top + 4 - ys) * 2 + 0.5, 0, 1)
        halo = np.exp(-np.clip(top - ys, 0, None) / 5.0) * 0.26 * (ys < top)
        a = np.clip(np.maximum(body, halo) * (1 - cap) + cap, 0, 1)
        rgb = tint * (1 - 0.45 * cap[..., None]) + 0.45 * cap[..., None]
        p = np.concatenate([rgb * a[..., None], a[..., None]], -1).reshape(WH, 2, w, 2, 4).mean(axis=(1, 3))
        al = np.maximum(p[..., 3:4], 1e-4)
        out.append(Image.fromarray((np.clip(np.concatenate([p[..., :3] / al, p[..., 3:4]], -1), 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA"))
    return stack(out)


def head_ball(key):
    im = glow((44, 44), (21.5, 21.5), 20, mix(TINT[key], (255, 255, 255), 0.3), 0.8)
    s = 4
    b = Image.new("RGBA", (44 * s, 44 * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(b)
    d.ellipse([14 * s, 14 * s, 30 * s, 30 * s], fill=(20, 20, 22, 255))
    d.ellipse([15.5 * s, 15.5 * s, 28.5 * s, 28.5 * s], fill=(255, 250, 238, 255))
    im.alpha_composite(b.resize((44, 44), Image.LANCZOS))
    return im


# ----------------------------------------------------------------------------------------------------------- TUI
def label(colour, height, just):
    return Obj([("version", 1),
                ("textStyle", obj(("version", 1),
                                  ("font", obj(("version", 1), ("name", FONT_NAME), ("style", "SemiBold"), ("height", float(height)))),
                                  ("colour", argb(colour)), ("justification", just + " verticallyCentred"), ("case", "Original"))),
                ("type", "Value"), ("handleName", "Data")])


DATA = obj(("version", 1), ("handleName", "Data"))


def strip_data(png, frames):
    return obj(("version", 2), ("imageType", "FilmStrip"), ("colour", "0"), ("image", png), ("numFrames", frames), ("handleName", "Data"))


def B(x, y, w, h):
    return "%d %d %d %d" % (x, y, w, h)


def value_colour(key):
    return mix(GOLD if key == "RACK" else TINT[key], (255, 255, 255), 0.25)


def cell_name(key, par):
    return "knob cell %s%s" % (key.lower(), " bi" if par in BIPOLAR else "")


def knob_defs():
    defs = []
    for key in ["RACK"] + SHAPERS:
        for suffix in ("", " bi"):
            ov = "knob overlay" + suffix
            acts = [action("Mouse Down", "Q-Link", "Data", ""), action("Double Click", "Show Overlay", "Data", ov),
                    action("Enter Pressed", "Show Overlay", "Data", ov)]
            defs.append(("knob cell %s%s" % (key.lower(), suffix), component_definition(acts, [
                entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "12ffffff"), ("outlineColour", argb(GOLD)),
                                            ("backgroundInset", 2.0), ("outlineThickness", 1.0)), B(0, 0, COL_W, CELL_H), "No", "Show", "WhenFocussed"),
                entry("knob", "Knob", knob_filmstrip_data("knob.png", FRAMES, drag="Vertical"), B((COL_W - KNOB) // 2, KNOB_Y - KNOB // 2, KNOB, KNOB),
                      "No", "Show", "Always"),
                entry("value", "Label", label(value_colour(key), 25, "horizontallyCentred"), B(14, VAL_Y + 1, COL_W - 28, VAL_H - 2), "No", "Show", "Always")],
                "00000000")))
    return defs


def rect_of(c):
    return B(c[0], c[1], c[2] - c[0], c[3] - c[1])


def column_children(key):
    ch = []
    for c, col in enumerate(columns(key)):
        for r, (_, par) in enumerate(col):
            if par in SWITCHES:
                n = par.lower()
                ch.append(entry(par, "Button", button_data("switch_%s_on.png" % n, "switch_%s_off.png" % n, 1, 1), rect_of(key_cut(switch_box(par))),
                                "Yes", "Show", "Always", remap=[("Data", HD(par))]))
            else:
                ch.append(entry(par, cell_name(key, par), DATA, B(COL_X[c], CELL_Y + r * PITCH, COL_W, CELL_H), "Yes", "Show", "Always",
                                remap=[("Data", HD(par))]))
    return ch


def rack_children():
    ch = []
    for i in range(8):
        box = rect_of(tile_cut(tile_box4(i)))
        x, y, w, h = tile_box(i)
        for k, s in enumerate(SHAPERS):
            cond = ["IndexedEnabling/%d/8/%s" % (k, HD("Place %d" % (i + 1)))]
            n = s.lower()
            ch.append(entry("place %d %s" % (i + 1, n), "Button", button_data("tile_%s_on.png" % n, "tile_%s_off.png" % n, 1, 1),
                            box, "No", "Hide", "Always", remap=[("Data", HD(s + " On"))], invalidating=cond))
            ch.append(entry("mix %d %s" % (i + 1, n), "Image", strip_data("mix_%s.png" % n, MIXF), B(x + 12, y + 140, 100, 24),
                            "No", "Hide", "Always", remap=[("Data", HD(s + " Mix"))], invalidating=cond))
            # the little meter would take the taps under it: a clear button over the whole tile has the last word
            ch.append(entry("tap %d %s" % (i + 1, n), "Button", button_data("hit_area.png", "hit_area.png", 1, 1),
                            B(x, y, w, h), "No", "Hide", "Always", remap=[("Data", HD(s + " On"))], invalidating=cond))
    for i in range(7):                                         # the key itself is on the plate
        ch.append(entry("swap %d" % (i + 1), "Button", button_data("hit_area.png", "hit_area.png", 1, 1), rect_of(swap_touch(i)), "No", "Show", "Always",
                        remap=[("Data", HD("Swap %d-%d" % (i + 1, i + 2)))]))
    return ch + column_children("RACK")


def shaper_children(key):
    n, ch = key.lower(), []
    bw = WW // BARS
    for i in range(BARS):
        ch.append(entry("bar %d" % i, "Image", strip_data("bar_%s.png" % n, BAR_F), B(WX + i * bw, WY, bw, WH), "No", "Show", "Always",
                        remap=[("Data", HD("%s Bar %d" % (key, i + 1)))]))
    for nm, img, a in (("head", "head_%s.png" % n, "Head"), ("pen pad", "clear.png", "Pen")):
        ch.append(entry(nm, "XYPad", obj(("version", 1), ("xPositionHandle", HD("%s %s X" % (key, a))), ("yPositionHandle", HD("%s %s Y" % (key, a))),
                                         ("image", img)), B(WX, WY, WW, WH), "No", "Show", "Always"))
    for k in range(6):
        ch.append(entry("pen %s" % PENS[k], "Button", button_data("pen_%d_on.png" % k, "pen_%d_off.png" % k, k, 6),
                        rect_of(key_cut(pen_box(k))), "No", "Show", "Always", remap=[("Data", HD("Pen"))]))
    ch.append(entry("on", "Button", button_data("on_%s.png" % n, "off_%s.png" % n, 1, 1), rect_of(key_cut(ON_BOX)), "No", "Show", "Always",
                    remap=[("Data", HD(key + " On"))]))
    return ch + column_children(key)


def build_tui(choices):
    defs, tabs = knob_defs(), []
    bgc = argb(PANEL)
    for name, fk, sub, key in PAGES:
        ch = rack_children() if key == "RACK" else shaper_children(key)
        tabs.append(obj(("version", 1), ("tabName", name), ("fnKeyIndex", fk), ("fnKeySubIndex", sub),
                        ("componentDefinition", component_definition([], ch, bgc, bg_image="bg_%s.png" % key.lower())), ("qlinkBoundsData", qrects())))
    defs.append(("knob overlay", overlay_component("KnobOverlay", knob_overlay_data(False), "ff1c1c1f")))
    defs.append(("knob overlay bi", overlay_component("KnobOverlay", knob_overlay_data(True), "ff1c1c1f")))
    bdefs, bch, brects = bent_board.tui_page(bent_spec.SPEC, HD)
    defs.extend(bdefs.items())
    tabs.append(obj(("version", 1), ("tabName", "BENT"), ("fnKeyIndex", 5), ("fnKeySubIndex", 0),
                    ("componentDefinition", component_definition([], bch, bgc, bg_image="bg_bent.png")), ("qlinkBoundsData", brects)))
    words = [obj(("key", HD(n)), ("value", c)) for n, c in choices.items()]
    local = [obj(("key", k), ("value", v)) for k, v in defs]
    return obj(("pageData", obj(("version", 1),
                                ("componentDefinitions", obj(("version", 2), ("importFiles", []), ("localComponentDefinitions", local))),
                                ("replacementStrings", words), ("info", obj(("version", 1), ("type", "CompleteDescription"))), ("tabs", tabs))))


def build_qlinks():
    def qmap(cols):
        m = {13 + c - 4 * r: P[p] for c, col in enumerate(cols) for r, p in enumerate(col)}
        return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))
    maps = []
    for _, fk, sub, key in PAGES:
        maps.append(obj(("Tab", fk + 1), ("SubTab", sub + 1), ("Bank Direction", "Column"), ("Q-Links", qmap([[p for _, p in c] for c in columns(key)]))))
    maps.append(obj(("Tab", 6), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", qmap(bent_spec.qlink_columns(bent_spec.SPEC)))))
    return obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("Screen Mode Q-Links", obj(("version", 4), ("map", maps))),
               ("Program Mode Q-Links", qmap([[p for _, p in c] for c in columns("RACK")])))


# ------------------------------------------------------------------------------------------------------ plates
def plate(name):
    p = os.path.join(PLATES, "plate_%s.png" % name)
    if not os.path.isfile(p):
        sys.exit("make_skin: %s is missing: run tools/panel_paint.py, then Blender on tools/render_plates.py" % p)
    return Image.open(p).convert("RGBA")


def assets():
    with open(os.path.join(PLATES, "pointer.json"), encoding="utf-8") as f:
        ptr = json.load(f)
    A = {"knob.png": indent_line_strip(KNOB, FRAMES, (KNOB / 2, KNOB / 2 + ptr["dy"]), (ptr["rx"], 0), (0, -ptr["ry"]), sweep=270,
                                       rho=(.16, .95), width=.19, depth=1.0, paint=(250, 248, 240)),
         "clear.png": Image.new("RGBA", (8, 8), (0, 0, 0, 0)), "hit_area.png": Image.new("RGBA", (8, 8), (0, 0, 0, 0))}
    A["bg_rack.png"] = plate("rack")
    lit = plate("rack_lit")
    for par in ("Level", "Engage"):
        n, c = par.lower(), key_cut(switch_box(par))
        A["switch_%s_on.png" % n], A["switch_%s_off.png" % n] = lit.crop(c), A["bg_rack.png"].crop(c)
    rest, lit = plate("tiles"), plate("tiles_lit")
    for i, s in enumerate(DEFAULT_ORDER):
        n, c = s.lower(), tile_cut(tile_box4(i))
        A["tile_%s_on.png" % n], A["tile_%s_off.png" % n] = lit.crop(c), rest.crop(c)
    for s in SHAPERS:
        n = s.lower()
        bg, lit = plate(n), plate(n + "_lit")
        tint = TINT[s]
        d = ImageDraw.Draw(bg)                                  # the grid in the window: sixteen steps, the quarters stronger
        for k in range(1, 16):
            x = WX + k * WW // 16
            d.line([x, WY, x, WY + WH - 1], fill=mix(GLASS, tint, 0.34 if k % 4 == 0 else 0.15) + (255,))
        for k in range(1, 4):
            y = WY + k * WH // 4
            d.line([WX, y, WX + WW - 1, y], fill=mix(GLASS, tint, 0.20) + (255,))
        A["bg_%s.png" % n] = bg
        A["on_%s.png" % n], A["off_%s.png" % n] = lit.crop(key_cut(ON_BOX)), bg.crop(key_cut(ON_BOX))
        if s == SHAPERS[0]:                                     # the pen keys are the same on every page
            for k in range(6):
                c = key_cut(pen_box(k))
                A["pen_%d_on.png" % k], A["pen_%d_off.png" % k] = lit.crop(c), bg.crop(c)
        A["bar_%s.png" % n], A["head_%s.png" % n], A["mix_%s.png" % n] = bar_strip(s), head_ball(s), mix_bar(s)
    return A


def live_font(size):
    d = os.path.join(SDK_TOOLS, "fonts")
    t = [f for f in sorted(os.listdir(d)) if f.startswith("Titillium") and "SemiBold" in f and "Italic" not in f]
    return font(os.path.join(d, t[0]) if t else F_SEMI, size)


def demo_curve(key):
    x = (np.arange(BARS) + 0.5) / BARS
    tri = 2 * np.abs(x * 4 % 1 - 0.5)
    return {"Time": 1 - 0.5 * x, "Drive": np.exp(-4 * (x * 4 % 1)), "Noise": np.where(x < 0.94, x / 0.94, (1 - x) / 0.06) ** 1.6,
            "Filter": 0.5 + 0.5 * np.cos(2 * np.pi * x), "Crush": np.array([1, .35, .7, .1, .85, .5, 0, .6])[(x * 8).astype(int)],
            "Volume": np.clip(1.05 * (1 - np.exp(-4.5 * np.clip(x - 0.03, 0, 1))), 0, 1), "Pan": tri, "Width": 1 - np.floor(x * 8) / 7}[key]


def preview(A, key, values, shown, frames=False):
    im = A["bg_%s.png" % key.lower()].copy()

    def put(name, n, norm, x, y):
        s = A[name]
        h, k = s.height // n, min(n - 1, int(round(norm * (n - 1))))
        im.alpha_composite(s.crop((0, k * h, s.width, (k + 1) * h)), (int(x), int(y)))

    def at(name, box):
        im.alpha_composite(A[name], (box[0], box[1]))
    if key == "RACK":
        for i, s in enumerate(DEFAULT_ORDER):
            x, y, w, h = tile_box(i)
            at("tile_%s_%s.png" % (s.lower(), "on" if s != "Crush" else "off"), tile_cut(tile_box4(i)))
            put("mix_%s.png" % s.lower(), MIXF, values[s + " Mix"], x + 12, y + 140)
    else:
        n = key.lower()
        v = demo_curve(key)
        for i in range(BARS):
            put("bar_%s.png" % n, BAR_F, float(v[i]), WX + i * WW // BARS, WY)
        k = 23
        im.alpha_composite(A["head_%s.png" % n], (int(WX + (k + .5) * WW / BARS - 22), int(WY + (1 - v[k]) * WH - 22)))
        for k in range(6):
            at("pen_%d_%s.png" % (k, "on" if k == 0 else "off"), key_cut(pen_box(k)))
        at("on_%s.png" % n, key_cut(ON_BOX))
    d = ImageDraw.Draw(im)
    for c, col in enumerate(columns(key)):
        for r, (_, par) in enumerate(col):
            x, y = COL_X[c], CELL_Y + r * PITCH
            if par in SWITCHES:
                at("switch_%s_on.png" % par.lower(), key_cut(switch_box(par)))
                continue
            put("knob.png", FRAMES, values[par], x + (COL_W - KNOB) // 2, y + KNOB_Y - KNOB // 2)
            d = ImageDraw.Draw(im)
            d.text((x + COL_W / 2, y + VAL_Y + VAL_H / 2), shown[par], font=live_font(19), fill=value_colour(key), anchor="mm")
    if frames:
        d = ImageDraw.Draw(im)
        for i, q in enumerate(qrects()):
            x, y, w, h = map(int, q.split())
            d.rounded_rectangle([x, y, x + w, y + h], 10, outline=(70, 255, 130, 255), width=3)
    return im.convert("RGB")


def check_touch(key):
    """No two touch controls may overlap (a later one would bury the earlier)."""
    boxes = [((c, r), (COL_X[c], CELL_Y + r * PITCH, COL_W, CELL_H)) for c in range(4) for r in range(4)]
    def whc(c):
        return c[0], c[1], c[2] - c[0], c[3] - c[1]
    if key == "RACK":
        boxes = [b for b in boxes if b[0] not in ((3, 2), (3, 3))]
        boxes += [(p, whc(key_cut(switch_box(p)))) for p in sorted(SWITCHES)]
        boxes += [("tile %d" % i, tile_box(i)) for i in range(8)] + [("swap %d" % i, whc(swap_touch(i))) for i in range(7)]
    else:
        boxes += [("window", (WX, WY, WW, WH)), ("on", whc(key_cut(ON_BOX)))] + [("pen %d" % k, whc(key_cut(pen_box(k)))) for k in range(6)]
    for i, (a, p) in enumerate(boxes):
        for b, q in boxes[i + 1:]:
            if p[0] < q[0] + q[2] and q[0] < p[0] + p[2] and p[1] < q[1] + q[3] and q[1] < p[1] + p[3]:
                sys.exit("make_skin: %s: %s and %s overlap" % (key, a, b))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview")
    a = ap.parse_args()
    with open(a.params, encoding="utf-8") as f:
        params = json.load(f)["params"]
    names = [p["name"] for p in params]
    if names != PARAMS:
        sys.exit("make_skin: not the parameters this skin was drawn for: %s" % [(i, x, y) for i, (x, y) in enumerate(zip(names, PARAMS)) if x != y][:4])
    choices = {}
    for p in params:
        if p["name"].startswith("Swap"):
            continue
        if p.get("kind") == "choice":
            choices[p["name"]] = list(p["choices"])
        elif p.get("kind") == "bool":
            choices[p["name"]] = ["Off", "On"]
    for pg in PAGES:
        check_touch(pg[3])
    shutil.rmtree(a.out, ignore_errors=True)
    os.makedirs(a.out)
    A = assets()
    A["bg_bent.png"] = bent_board.render_page(bent_spec.SPEC).convert("RGBA")
    A.update(bent_board.make_assets(bent_spec.SPEC))
    raw = 0
    for n, im in A.items():
        if im.height > 30300:
            sys.exit("make_skin: %s is %d px tall, more than any strip proven on an MPC" % (n, im.height))
        (im.convert("RGB") if n.startswith("bg_") else im).save(os.path.join(a.out, n), optimize=True)
        raw += im.width * im.height * 4
    for n, j in (("TUI.json", build_tui(choices)), ("Q-Links.json", build_qlinks())):
        with open(os.path.join(a.out, n), "w", encoding="utf-8", newline="\n") as f:
            f.write(dump_json(j) + "\n")
    if a.preview:
        shutil.rmtree(a.preview, ignore_errors=True)
        os.makedirs(a.preview)
        vals = {p["name"]: float(p.get("default") or 0) for p in params}
        shown = {p["name"]: p.get("display", "") for p in params}
        demo = {"Time": 1.0, "Filter": 0.7, "Volume": 1.0, "Width": 0.4}
        for s in SHAPERS:
            vals[s + " Mix"] = demo.get(s, 0.0)
            shown[s + " Mix"] = "%d %%" % round(100 * vals[s + " Mix"])
        for i, (tab, _, _, key) in enumerate(PAGES):
            preview(A, key, vals, shown).save(os.path.join(a.preview, "Curvez - %d %s.png" % (i + 1, tab)))
        preview(A, "Filter", vals, shown, True).save(os.path.join(a.preview, "Curvez - Q-Link columns.png"))
        bent_board.page_with_widgets(A["bg_bent.png"], bent_spec.SPEC, A, bent_spec.DEMO).convert("RGB").save(os.path.join(a.preview, "Curvez - BENT.png"))
    size = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    print("make_skin: %d files, %.1f MB on disk, %.0f MB unpacked" % (len(os.listdir(a.out)), size / 1e6, raw / 1e6))


if __name__ == "__main__":
    main()
