#!/usr/bin/env python3
"""Curvez skin: writes Plugin Skins (TUI.json, Q-Links.json, every PNG) from code, plus screen previews.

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

Art: everything is drawn here. The knobs are plain black ones with a white line and the background is one calm slate (owner,
2026-12-24: no gold knobs, simple, not much colour; the rest of the colours stay as in 0.1.1).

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
COL_X, COL_W = [48, 856, 986, 1116], 108
CELL_Y, CELL_H, PITCH = 22, 138, 148
KNOB, KNOB_Y, VAL_Y = 70, 31, 104
WX, WW, WY, WH = 188, 640, 100, 360       # the curve window's plot: 64 columns of 10
BARS, BAR_F = 64, 45                      # 45 x 360 = 16200 px: the MPC loads images up to 16384 px. Same as kBarFrames in src/cvz_programs.h
PEN_Y, PEN_H, PEN_W, PEN_P = 488, 108, 100, 108
TILE_W, TILE_H, SWAP_W, TILE_Y = 124, 186, 48, [92, 344]
MIXF = 21

PANEL = (62, 67, 75)
PLATE = (37, 39, 44)
INK = (232, 226, 212)
DIM = (172, 167, 156)
GOLD = (214, 180, 108)
GLASS = (15, 16, 19)
TINT = {"Time": (94, 186, 178), "Drive": (222, 120, 66), "Noise": (196, 184, 160), "Filter": (104, 152, 220), "Crush": (212, 104, 136),
        "Volume": (224, 178, 86), "Pan": (164, 138, 214), "Width": (134, 184, 108)}


def HD(name):
    return "Parameter %d" % P[name]


def argb(c, a=255):
    return "%02x%02x%02x%02x" % (a, c[0], c[1], c[2])


def qrects():
    return ["%d %d %d %d" % (x - 8, CELL_Y - 8, COL_W + 16, 3 * PITCH + CELL_H + 16) for x in COL_X]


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


LIGHT = np.array([-0.42, -0.62, 0.66]) / np.linalg.norm([-0.42, -0.62, 0.66])


def down(prem, w, h):
    a = prem.reshape(h, SS, w, SS, 4).mean(axis=(1, 3))
    al = a[..., 3:4]
    rgb = np.where(al > 1e-4, a[..., :3] / np.maximum(al, 1e-4), 0)
    return Image.fromarray((np.clip(np.concatenate([rgb, al], -1), 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA")


def moulded(size, box, r, col, depth=1.0, shadow=0.5):
    """A raised key: rounded box with a soft bevel, a gentle fall of light and a soft shadow."""
    w, h = size[0] * SS, size[1] * SS
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle([b * SS for b in box], r * SS, fill=255)
    a = np.asarray(m, float) / 255
    dist = distance_transform_edt(a > 0.5) / SS
    hgt = np.sqrt(np.clip(1 - (1 - np.clip(dist / 6.0, 0, 1)) ** 2, 0, 1)) * 6.0 * depth
    gy, gx = np.gradient(gaussian_filter(hgt, SS * 0.7), 1.0 / SS)
    lam = (-gx * LIGHT[0] - gy * LIGHT[1] + LIGHT[2]) / np.sqrt(gx ** 2 + gy ** 2 + 1) / LIGHT[2]
    lum = lam * (1.06 - 0.14 * np.linspace(0, 1, h)[:, None])
    rgb = np.clip(np.array(col) / 255.0 * np.minimum(lum, 1)[..., None] + np.clip(lum - 1, 0, 1)[..., None] * 0.42, 0, 1)
    sh = gaussian_filter(np.roll(a, (3 * SS, SS), (0, 1)), SS * 2.4) * shadow
    prem = np.zeros((h, w, 4))
    prem[..., :3] = rgb * a[..., None]
    prem[..., 3] = a + (1 - a) * sh
    return down(prem, size[0], size[1])


def glow(size, xy, rad, col, strength=1.0):
    ys, xs = np.mgrid[0:size[1], 0:size[0]].astype(float)
    d = np.hypot(xs - xy[0], ys - xy[1]) / rad
    a = np.clip(np.exp(-(d * 1.5) ** 2) * strength, 0, 1)
    im = np.zeros((size[1], size[0], 4), np.uint8)
    im[..., :3] = col
    im[..., 3] = (a * 255).astype(np.uint8)
    return Image.fromarray(im, "RGBA")


def led(im, x, y, col, on):
    if on:
        im.alpha_composite(glow(im.size, (x, y), 17, col, 0.65))
    s = 4
    b = Image.new("RGBA", (20 * s, 20 * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(b)
    d.ellipse([2 * s, 2 * s, 18 * s, 18 * s], fill=(12, 12, 14, 255))
    d.ellipse([4 * s, 4 * s, 16 * s, 16 * s], fill=(mix(col, (255, 255, 255), 0.25) if on else mix(col, (20, 20, 22), 0.78)) + (255,))
    d.ellipse([6 * s, 5.4 * s, 10.5 * s, 9 * s], fill=(255, 255, 255, 210 if on else 60))
    im.alpha_composite(b.resize((20, 20), Image.LANCZOS), (int(x - 10), int(y - 10)))


_bg = {}


def base_panel():
    """The background: satin slate, one colour, a soft fall of light and a very fine grain."""
    if "p" in _bg:
        return _bg["p"].copy()
    rng = np.random.default_rng(96)
    ys, xs = np.mgrid[0:H_, 0:W].astype(float)
    n = gaussian_filter(rng.normal(size=(H_, W)), 0.7) * 1.6
    lum = 1.10 - 0.20 * ys / H_ - 0.10 * (np.abs(xs - W / 2) / (W / 2)) ** 2.5
    rgb = np.clip(np.array(PANEL)[None, None] * lum[..., None] + n[..., None], 0, 255)
    im = Image.fromarray(np.concatenate([rgb, np.full((H_, W, 1), 255.0)], -1).astype(np.uint8), "RGBA")
    d = ImageDraw.Draw(im, "RGBA")
    d.line([0, 0, W, 0], fill=mix(PANEL, (255, 255, 255), 0.16) + (255,))
    d.line([0, H_ - 1, W, H_ - 1], fill=mix(PANEL, (0, 0, 0), 0.5) + (255,))
    _bg["p"] = im
    return im.copy()


def knob_strip(frames=128, sweep=300.0):
    """A plain black knob: fluted skirt, smooth satin cap, white line, eleven printed ticks."""
    n, ss = KNOB, 4
    c = n / 2
    ys, xs = (np.mgrid[0:n * ss, 0:n * ss] + 0.5) / ss - c
    r, th = np.hypot(xs, ys), np.arctan2(xs, -ys)
    R, RC = 27.0, 20.4                                         # the skirt's and the cap's radius

    def disc(rad, x=0.0, y=0.0):
        return np.clip((rad - np.hypot(xs - x, ys - y)) * ss + 0.5, 0, 1)

    def over(dst, rgb, a):
        a = a[..., None]
        dst[..., :3] = dst[..., :3] * (1 - a) + np.asarray(rgb, float) * a
        dst[..., 3:] = dst[..., 3:] * (1 - a) + a
    under = np.zeros((n * ss, n * ss, 4))
    for k in range(11):                                        # ticks, the ends and the middle a little stronger
        t = math.radians(-sweep / 2 + sweep * k / 10)
        u, v = xs * math.sin(t) - ys * math.cos(t), xs * math.cos(t) + ys * math.sin(t)
        m = np.clip((0.7 - np.abs(v)) * ss + 0.5, 0, 1) * np.clip((u - 30.6) * ss + 0.5, 0, 1) * np.clip((34.4 - u) * ss + 0.5, 0, 1)
        over(under, np.array(INK) / 255, m * (0.85 if k in (0, 5, 10) else 0.45))
    sh = gaussian_filter(disc(R, 1.2, 3.2), 2.2 * ss)
    over(under, (0, 0, 0), sh * 0.6)
    lx, ly = -0.42, -0.72                                      # light from the upper left, as on the keys
    side = (xs * lx + ys * ly) / np.maximum(r, 1e-3)           # -1 .. 1: how much an outward edge faces the light
    out = []
    for f in range(frames):
        ang = math.radians(-sweep / 2 + sweep * f / (frames - 1))
        im = under.copy()
        flute = 0.5 + 0.5 * np.cos((th - ang) * 30)
        lum = 0.21 + 0.15 * side + 0.09 * flute * (0.7 + side)
        lum = lum + 0.26 * np.exp(-((r - R + 0.9) / 0.6) ** 2) * np.clip(0.35 + side, 0, 1)      # the lit rim keeps it off the plate
        over(im, np.clip(lum, 0.03, 1)[..., None] * np.array([1.0, 1.01, 1.05]), disc(R))
        over(im, (0.03, 0.03, 0.035), disc(RC + 1.0))
        cap = 0.275 - 0.0050 * (ys + 0.55 * xs) + 0.30 * np.exp(-((r - RC + 0.8) / 0.7) ** 2) * np.clip(0.15 + side, 0, 1)
        over(im, np.clip(cap, 0, 1)[..., None] * np.array([1.0, 1.01, 1.05]), disc(RC))
        u, v = xs * math.sin(ang) - ys * math.cos(ang), xs * math.cos(ang) + ys * math.sin(ang)
        q = np.hypot(np.maximum(np.maximum(8.0 - u, u - (R - 3.0)), 0), v)       # the line: a round-ended bar
        over(im, (0.02, 0.02, 0.02), np.clip((2.5 - q) * ss + 0.5, 0, 1) * 0.6)
        over(im, (0.97, 0.96, 0.93), np.clip((1.75 - q) * ss + 0.5, 0, 1))
        p = np.concatenate([im[..., :3] * im[..., 3:], im[..., 3:]], -1).reshape(n, ss, n, ss, 4).mean(axis=(1, 3))
        p[..., :3] /= np.maximum(p[..., 3:], 1e-4)
        out.append(Image.fromarray((np.clip(p, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA"))
    return stack(out)


def plate(im, box, r, col=PLATE):
    """A shallow recess with a lit lower lip."""
    x0, y0, x1, y1 = box
    im.alpha_composite(rounded(im.size, (x0, y0 + 1.5, x1, y1 + 1.5), r, (86, 85, 86, 150), 2))
    im.alpha_composite(rounded(im.size, (x0 - 0.5, y0 - 1, x1 + 0.5, y1), r, (12, 12, 14), 2))
    im.alpha_composite(rounded(im.size, (x0 + 1, y0 + 1.5, x1 - 1, y1 - 0.5), r - 1, col, 2))


def columns_bg(im, key):
    for q, col in zip(qrects(), columns(key)):
        x, y, w, h = map(int, q.split())
        plate(im, (x, y, x + w, y + h), 12)
        for r, (lab, par) in enumerate(col):
            cy = CELL_Y + r * PITCH
            tint = TINT[lab] if key == "RACK" and lab in TINT else INK
            f = font(F_SEMI, 25 if len(lab) < 10 else 23)
            text(im, (x + w / 2, cy + 14), lab, f, tint, track=0.3)
            if r:
                d = ImageDraw.Draw(im, "RGBA")
                d.line([x + 12, cy - 6, x + w - 12, cy - 6], fill=(14, 14, 16, 255))
                d.line([x + 12, cy - 5, x + w - 12, cy - 5], fill=(70, 69, 70, 150))


def glass(im, box, r=14):
    x0, y0, x1, y1 = box
    plate(im, (x0 - 6, y0 - 6, x1 + 6, y1 + 6), r + 5, (24, 24, 27))
    im.alpha_composite(rounded(im.size, box, r, GLASS, 2))


def mark(im, x1, yc, w):
    gc_mark.stamp(im, x1 - w, yc - w / gc_mark.ASPECT / 2, w, GOLD)


def shaper_bg(key):
    im = base_panel()
    columns_bg(im, key)
    tint = TINT[key]
    text(im, (WX - 2, 46), key.upper(), font(F_BLACK, 50), tint, anchor="lm", track=1.0)
    mark(im, WX + WW - 108, 45, 118)
    glass(im, (WX - 2, WY - 2, WX + WW + 2, WY + WH + 2), 6)
    d = ImageDraw.Draw(im, "RGBA")
    for k in range(17):                                        # sixteen steps, the quarters stronger
        x = WX + k * WW // 16
        d.line([x, WY, x, WY + WH], fill=mix(GLASS, tint, 0.34 if k % 4 == 0 else 0.15) + (255,))
    for k in range(5):
        y = WY + k * WH // 4
        d.line([WX, y, WX + WW, y], fill=mix(GLASS, tint, 0.20) + (255,))
    return im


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


def tile(key, on):
    """One effect of the chain as a module in the rack: the whole tile is its On switch."""
    w, h = TILE_W, TILE_H
    tint = TINT[key]
    im = moulded((w, h), (3, 2, w - 4, h - 7), 10, mix((52, 52, 57), tint, 0.10 if on else 0.0), 0.9)
    im.alpha_composite(rounded((w, h), (11, 44, w - 12, 122), 7, (12, 12, 14)))
    im.alpha_composite(rounded((w, h), (12, 45, w - 13, 121), 6, mix(GLASS, tint, 0.16) if on else (24, 24, 27)))
    if on:
        g = curve_icon(key, 74, 50, tint, 5.0).filter(ImageFilter.GaussianBlur(5))
        im.alpha_composite(g, ((w - 74) // 2, 58))
    im.alpha_composite(curve_icon(key, 74, 50, mix(tint, (255, 255, 255), 0.25) if on else mix(tint, (40, 40, 44), 0.62)), ((w - 74) // 2, 58))
    text(im, (12, 24), key, font(F_SEMI, 25 if len(key) < 6 else 23), INK if on else DIM, anchor="lm", track=0.3)
    led(im, w - 23, 24, tint, on)
    return im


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


def swap_key(wide):
    w, h = (SWAP_W, 74) if not wide else (96, 48)
    im = moulded((w, h), (3, 2, w - 4, h - 6), 9, (62, 61, 64), 0.8)
    s = 4
    g = Image.new("RGBA", (w * s, h * s), GOLD + (0,))
    d = ImageDraw.Draw(g)
    cx, cy, L = w / 2 - 0.5, h / 2 - 2, 10 if not wide else 13
    for dy, sg in ((-6, 1), (6, -1)):                          # two arrows past each other
        y = cy + dy
        d.line([((cx - L) * s, y * s), ((cx + L) * s, y * s)], fill=GOLD + (255,), width=int(2.8 * s))
        tip = cx + sg * (L + 3)
        d.polygon([(tip * s, y * s), ((tip - sg * 8) * s, (y - 5.5) * s), ((tip - sg * 8) * s, (y + 5.5) * s)], fill=GOLD + (255,))
    im.alpha_composite(g.resize((w, h), Image.LANCZOS))
    return im


def tile_box(i):
    r, c = divmod(i, 4)
    return WX + c * (TILE_W + SWAP_W), TILE_Y[r], TILE_W, TILE_H


def swap_box(i):
    """The key between places i and i+1 (0-based)."""
    if i == 3:
        return WX + WW // 2 - 48, TILE_Y[0] + TILE_H + 9, 96, 48
    x, y, w, h = tile_box(i)
    return x + w, y + (h - 74) // 2, SWAP_W, 74


def rack_bg():
    im = base_panel()
    columns_bg(im, "RACK")
    text(im, (WX - 2, 46), "CURVEZ", font(F_BLACK, 50), INK, anchor="lm", track=1.0)
    mark(im, WX + WW, 45, 128)
    y0, y1 = TILE_Y[0] + TILE_H // 2, TILE_Y[1] + TILE_H // 2     # the cable: through the first row, round, through the second
    ym = TILE_Y[0] + TILE_H + 33
    path = [(WX - 14, y0), (WX + WW + 12, y0), (WX + WW + 12, ym), (WX - 14, ym), (WX - 14, y1), (WX + WW + 12, y1)]
    lay = Image.new("RGBA", (W * 2, H_ * 2), (0, 0, 0, 0))
    dd = ImageDraw.Draw(lay)
    for wid, col in ((9, (10, 10, 12, 255)), (5, mix(GOLD, (60, 50, 30), 0.35) + (255,)), (1.6, mix(GOLD, (255, 255, 255), 0.4) + (255,))):
        for a, b in zip(path, path[1:]):
            dd.line([a[0] * 2, a[1] * 2, b[0] * 2, b[1] * 2], fill=col, width=int(wid * 2))
        for x, y in path[1:-1]:
            dd.ellipse([x * 2 - wid, y * 2 - wid, x * 2 + wid, y * 2 + wid], fill=col)
    im.alpha_composite(lay.resize((W, H_), Image.LANCZOS))
    f = font(F_SEMI, 24)
    text(im, (WX + WW / 2, 566), "Tap a box to switch it, tap the arrows to swap two.", f, mix(DIM, INK, 0.45), track=0.2)
    text(im, (WX + WW / 2, 594), "The knobs on the right bring each effect in.", f, mix(DIM, INK, 0.45), track=0.2)
    return im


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


def pen_key(k, on):
    w, h = PEN_W, PEN_H
    im = moulded((w, h), (3, 2, w - 4, h - 7), 10, GOLD if on else (58, 57, 61), 0.9)
    col = (28, 26, 24) if on else INK
    s = 4
    g = Image.new("RGBA", (60 * s, 38 * s), col + (0,))
    d = ImageDraw.Draw(g)
    N = 60
    if k == 0:
        pts = [(u / N, 0.5 - 0.34 * math.sin(2 * math.pi * u / N * 1.15 + 0.4) * (0.6 + 0.4 * math.sin(5 * u / N))) for u in range(N + 1)]
    elif k == 1:
        pts = [(0, .75), (.25, .75), (.25, .25), (.5, .25), (.5, .55), (.75, .55), (.75, .12), (1, .12)]
    elif k == 2:
        pts = [(0, .12), (.5, .88), (.5, .12), (1, .88)]
    elif k == 3:
        pts = [(0, .88), (.5, .12), (.5, .88), (1, .12)]
    elif k == 4:
        pts = [(u / N, 0.88 - 0.76 * abs(math.sin(2 * math.pi * u / N))) for u in range(N + 1)]
    else:
        pts = [(0, .2), (1, .2)]
    q = [((2 + a * 56) * s, (2 + b * 34) * s) for a, b in pts]
    d.line(q, fill=col + (255,), width=int(3.4 * s), joint="curve")
    if k == 5:
        for x in range(5):
            d.line([((4 + x * 12) * s, 22 * s), ((10 + x * 12) * s, 22 * s)], fill=col + (130,), width=int(2.4 * s))
    im.alpha_composite(g.resize((60, 38), Image.LANCZOS), ((w - 60) // 2, 17))
    text(im, (w / 2, 77), PENS[k], font(F_SEMI, 25), col, track=0.3)
    return im


def on_key(key, on):
    w, h = 96, 58
    im = moulded((w, h), (3, 2, w - 4, h - 6), 10, (66, 65, 69) if on else (50, 49, 53), 0.8)
    led(im, 26, 27, TINT[key], on)
    text(im, (60, 27), "On" if on else "Off", font(F_SEMI, 26), INK if on else DIM)
    return im


def switch_cell(on):
    w, h = COL_W, CELL_H
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    x0 = w // 2 - 22
    im.alpha_composite(rounded((w, h), (x0 - 2, 33, x0 + 46, 100), 12, (13, 13, 15)))
    y = 36 if on else 66
    im.alpha_composite(moulded((w, h), (x0 + 2, y, x0 + 42, y + 31), 8, GOLD if on else (104, 102, 104), 0.8, 0.3))
    text(im, (w / 2, 118), "On" if on else "Off", font(F_SEMI, 25), INK if on else DIM)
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


def knob_defs():
    defs = []
    for name, ov in (("knob cell", "knob overlay"), ("knob cell bi", "knob overlay bi")):
        acts = [action("Mouse Down", "Q-Link", "Data", ""), action("Double Click", "Show Overlay", "Data", ov),
                action("Enter Pressed", "Show Overlay", "Data", ov)]
        defs.append((name, component_definition(acts, [
            entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "12ffffff"), ("outlineColour", argb(GOLD)),
                                        ("backgroundInset", 2.0), ("outlineThickness", 1.0)), B(0, 0, COL_W, CELL_H), "No", "Show", "WhenFocussed"),
            entry("knob", "Knob", knob_filmstrip_data("knob.png", 128, drag="Vertical"), B((COL_W - KNOB) // 2, KNOB_Y, KNOB, KNOB), "No", "Show", "Always"),
            entry("value", "Label", label(GOLD, 25, "horizontallyCentred"), B(0, VAL_Y, COL_W, 28), "No", "Show", "Always")], "00000000")))
    return defs


def column_children(key):
    ch = []
    for c, col in enumerate(columns(key)):
        for r, (_, par) in enumerate(col):
            box = B(COL_X[c], CELL_Y + r * PITCH, COL_W, CELL_H)
            if par in SWITCHES:
                ch.append(entry(par, "Button", button_data("switch_on.png", "switch_off.png", 1, 1), box, "Yes", "Show", "Always", remap=[("Data", HD(par))]))
            else:
                ch.append(entry(par, "knob cell" + (" bi" if par in BIPOLAR else ""), DATA, box, "Yes", "Show", "Always", remap=[("Data", HD(par))]))
    return ch


def rack_children():
    ch = []
    for i in range(8):
        x, y, w, h = tile_box(i)
        for k, s in enumerate(SHAPERS):
            cond = ["IndexedEnabling/%d/8/%s" % (k, HD("Place %d" % (i + 1)))]
            n = s.lower()
            ch.append(entry("place %d %s" % (i + 1, n), "Button", button_data("tile_%s_on.png" % n, "tile_%s_off.png" % n, 1, 1),
                            B(x, y, w, h), "No", "Hide", "Always", remap=[("Data", HD(s + " On"))], invalidating=cond))
            ch.append(entry("mix %d %s" % (i + 1, n), "Image", strip_data("mix_%s.png" % n, MIXF), B(x + 12, y + 134, 100, 24),
                            "No", "Hide", "Always", remap=[("Data", HD(s + " Mix"))], invalidating=cond))
            # the little meter would take the taps under it: a clear button over the whole tile has the last word
            ch.append(entry("tap %d %s" % (i + 1, n), "Button", button_data("hit_area.png", "hit_area.png", 1, 1),
                            B(x, y, w, h), "No", "Hide", "Always", remap=[("Data", HD(s + " On"))], invalidating=cond))
    for i in range(7):
        img = "swap_wide.png" if i == 3 else "swap.png"
        ch.append(entry("swap %d" % (i + 1), "Button", button_data(img, img, 1, 1), B(*swap_box(i)), "No", "Show", "Always",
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
                        B(WX + k * PEN_P, PEN_Y, PEN_W, PEN_H), "No", "Show", "Always", remap=[("Data", HD("Pen"))]))
    ch.append(entry("on", "Button", button_data("on_%s.png" % n, "off_%s.png" % n, 1, 1), B(WX + WW - 94, 17, 96, 58), "No", "Show", "Always",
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


# ------------------------------------------------------------------------------------------------------ previews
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
    if key == "RACK":
        for i, s in enumerate(["Time", "Drive", "Filter", "Crush", "Noise", "Volume", "Pan", "Width"]):
            x, y, w, h = tile_box(i)
            m = values[s + " Mix"]
            im.alpha_composite(A["tile_%s_%s.png" % (s.lower(), "on" if s != "Crush" else "off")], (x, y))
            put("mix_%s.png" % s.lower(), MIXF, m, x + 12, y + 134)
        for i in range(7):
            x, y, w, h = swap_box(i)
            im.alpha_composite(A["swap_wide.png" if i == 3 else "swap.png"], (x, y))
    else:
        n = key.lower()
        v = demo_curve(key)
        for i in range(BARS):
            put("bar_%s.png" % n, BAR_F, float(v[i]), WX + i * WW // BARS, WY)
        k = 23
        im.alpha_composite(A["head_%s.png" % n], (int(WX + (k + .5) * WW / BARS - 22), int(WY + (1 - v[k]) * WH - 22)))
        for k in range(6):
            im.alpha_composite(A["pen_%d_%s.png" % (k, "on" if k == 0 else "off")], (WX + k * PEN_P, PEN_Y))
        im.alpha_composite(A["on_%s.png" % n], (WX + WW - 94, 17))
    for c, col in enumerate(columns(key)):
        for r, (_, par) in enumerate(col):
            x, y = COL_X[c], CELL_Y + r * PITCH
            if par in SWITCHES:
                im.alpha_composite(A["switch_on.png"], (x, y))
                continue
            put("knob.png", 128, values[par], x + (COL_W - KNOB) // 2, y + KNOB_Y)
            text(im, (x + COL_W / 2, y + VAL_Y + 14), shown[par], live_font(20), GOLD)
    if frames:
        d = ImageDraw.Draw(im)
        for i, q in enumerate(qrects()):
            x, y, w, h = map(int, q.split())
            d.rounded_rectangle([x, y, x + w, y + h], 10, outline=(224, 48, 60, 255), width=3 if i == 0 else 1)
    return im.convert("RGB")


def check_touch(key):
    """No two touch controls may overlap (a later one would bury the earlier)."""
    boxes = [((c, r), (COL_X[c], CELL_Y + r * PITCH, COL_W, CELL_H)) for c in range(4) for r in range(4)]
    if key == "RACK":
        boxes += [("tile %d" % i, tile_box(i)) for i in range(8)] + [("swap %d" % i, swap_box(i)) for i in range(7)]
    else:
        boxes += [("window", (WX, WY, WW, WH)), ("on", (WX + WW - 94, 17, 96, 58))] + [("pen %d" % k, (WX + k * PEN_P, PEN_Y, PEN_W, PEN_H)) for k in range(6)]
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
    A = {"knob.png": knob_strip(), "clear.png": Image.new("RGBA", (8, 8), (0, 0, 0, 0)),
         "hit_area.png": Image.new("RGBA", (8, 8), (0, 0, 0, 0)),
         "switch_on.png": switch_cell(True), "switch_off.png": switch_cell(False), "swap.png": swap_key(False), "swap_wide.png": swap_key(True),
         "bg_rack.png": rack_bg()}
    for k in range(6):
        A["pen_%d_on.png" % k], A["pen_%d_off.png" % k] = pen_key(k, True), pen_key(k, False)
    for s in SHAPERS:
        n = s.lower()
        A["bg_%s.png" % n] = shaper_bg(s)
        A["bar_%s.png" % n], A["head_%s.png" % n], A["mix_%s.png" % n] = bar_strip(s), head_ball(s), mix_bar(s)
        A["tile_%s_on.png" % n], A["tile_%s_off.png" % n] = tile(s, True), tile(s, False)
        A["on_%s.png" % n], A["off_%s.png" % n] = on_key(s, True), on_key(s, False)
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
