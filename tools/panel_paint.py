#!/usr/bin/env python3
"""panel_paint.py - the print on Curvez's panel and key caps (3x), and where every 3D part sits, into build/chassis/.
Then render_plates.py (Blender) bakes them into tools/plates/, and make_skin.py cuts the skin from those plates.

    python tools/panel_paint.py && blender -b -P tools/render_plates.py
"""
import json
import math
import os

from PIL import Image, ImageDraw, ImageFilter

import make_skin as M

S = 3
OUT = os.path.join(M.PROJ, "build", "chassis")
INK, SOFT, LINE = (244, 238, 224), (196, 190, 178), (126, 134, 148)
CREAM, GOLD, CAP = (226, 214, 186), (232, 192, 112), (70, 72, 82)
BLACK = os.path.join(M.HERE, "fonts", "TitilliumWeb-Black.ttf")
MEDIUM = os.path.join(M.HERE, "fonts", "BarlowSemiCondensed-Medium.ttf")
SUB = {"RACK": "eight effects, one curve each", "Time": "half speed, tape stop, repeats, reverse", "Volume": "the level: pumps, gates, tremolo",
       "Filter": "the cutoff of sixteen filters", "Drive": "ten kinds of drive", "Crush": "bits and sample rate",
       "Noise": "twelve noises that follow the sound", "Pan": "the position, left and right", "Width": "the stereo width"}


def width(s, size, track=0.0, path=M.F_SEMI):
    f = M.font(path, size * S)
    return sum(f.getlength(c) for c in s) / S + track * (len(s) - 1)


def text(d, x, y, s, size, fill, anchor="l", track=0.0, path=M.F_SEMI):
    f = M.font(path, size * S)
    w = width(s, size, track, path)
    cx = x - {"l": 0, "m": w / 2.0, "r": w}[anchor]
    for c in s:
        d.text((cx * S, y * S), c, font=f, fill=fill, anchor="lm")
        cx += f.getlength(c) / S + track
    return w


def frame(im, box, title, colour):
    """A thin frame with a title tab: one Q-Link group."""
    x0, y0, x1, y1 = box
    veil = Image.new("RGBA", im.size)
    ImageDraw.Draw(veil).rounded_rectangle([v * S for v in box], radius=9 * S, fill=(8, 10, 14, 70), outline=LINE + (255,), width=int(1.5 * S))
    im.alpha_composite(veil)
    d = ImageDraw.Draw(im)
    w = width(title, 19, 1.8)
    d.rounded_rectangle([x0 * S, y0 * S, (x0 + w + 30) * S, (y0 + 26) * S], radius=9 * S, fill=colour)
    d.rectangle([x0 * S, (y0 + 12) * S, (x0 + 12) * S, (y0 + 26) * S], fill=colour)
    d.rectangle([(x0 + w + 18) * S, y0 * S, (x0 + w + 30) * S, (y0 + 12) * S], fill=colour)
    text(d, x0 + 15, y0 + 12.5, title, 19, (24, 24, 28), "l", 1.8)


def header(im, key):
    d = ImageDraw.Draw(im)
    M.gc_mark.stamp(im, 66 * S, int((31 - 112 / M.gc_mark.ASPECT / 2) * S), 112 * S, M.GOLD)
    x = 198 + text(d, 198, 31, "CURVEZ", 34, INK, "l", 2.0, BLACK) + 20
    d.line([x * S, 17 * S, x * S, 45 * S], fill=SOFT, width=2 * S)
    text(d, x + 20, 32, SUB[key], 22, SOFT, "l", 0.4, MEDIUM)
    text(d, 1212, 31, key.upper(), 32, GOLD if key == "RACK" else M.TINT[key], "r", 3.0, BLACK)


def cells(d, key):
    """Names and knob scales of the sixteen places; returns the knobs and value windows to build."""
    knobs = []
    for c, col in enumerate(M.columns(key)):
        for r, (lab, par) in enumerate(col):
            x, y = M.COL_X[c], M.CELL_Y + r * M.PITCH
            tint = M.TINT[lab] if key == "RACK" and lab in M.TINT else INK
            text(d, x + M.COL_W / 2, y + 13, lab.upper(), 20 if len(lab) > 8 else 22, tint, "m", 0.8)
            if par in M.SWITCHES:
                continue
            kx, ky = x + M.COL_W // 2, y + M.KNOB_Y
            for j in range(11):
                a = math.radians(-135 + 27 * j)
                big = j in (0, 5, 10)
                d.line([((kx + q * math.sin(a)) * S, (ky - q * math.cos(a)) * S) for q in (32, 38 if big else 36)],
                       fill=INK if big else SOFT, width=2 * S)
            knobs.append(dict(knob=(kx, ky), window=(x + 14, y + M.VAL_Y, x + M.COL_W - 14, y + M.VAL_Y + M.VAL_H)))
    return knobs


def cap(w, h, col):
    return Image.new("RGB", (w * S, h * S), col)


def word_cap(box, label, on, col=GOLD):
    w, h = box[2] - box[0], box[3] - box[1]
    im = cap(w, h, col if on else CAP)
    text(ImageDraw.Draw(im), w / 2, h / 2, label, 26, (28, 24, 18) if on else INK, "m", 1.0)
    return im


def pen_cap(k, on):
    x0, y0, x1, y1 = M.pen_box(k)
    ink = (28, 24, 18) if on else INK
    im = cap(x1 - x0, y1 - y0, M.GOLD if on else CAP)
    d = ImageDraw.Draw(im)
    wave = [(u / 40, 0.5 - 0.36 * math.sin(2 * math.pi * u / 40 * 1.15 + 0.4)) for u in range(41)]
    pts = [wave, [(0, .8), (.25, .8), (.25, .25), (.5, .25), (.5, .55), (.75, .55), (.75, .1), (1, .1)],
           [(0, .1), (.5, .9), (.5, .1), (1, .9)], [(0, .9), (.5, .1), (.5, .9), (1, .1)],
           [(u / 40, 0.9 - 0.8 * abs(math.sin(2 * math.pi * u / 40))) for u in range(41)], [(0, .5), (1, .5)]][k]
    d.line([((22 + a * 56) * S, (16 + b * 40) * S) for a, b in pts], fill=ink, width=4 * S, joint="curve")
    text(d, (x1 - x0) / 2, 80, M.PENS[k], 27, ink, "m", 0.5)
    return im


def tile_cap(s, on):
    w, h = M.TILE_W, M.TILE_H
    tint = M.TINT[s]
    im = Image.new("RGBA", (w * S, h * S), M.mix((66, 68, 78), tint, 0.20 if on else 0.0) + (255,))
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, w * S, 7 * S], fill=(tint if on else M.mix(tint, (60, 60, 66), 0.65)) + (255,))
    d.rounded_rectangle([10 * S, 46 * S, (w - 10) * S, 128 * S], 8 * S, fill=(8, 9, 12, 255))
    icon = M.curve_icon(s, 78 * S, 54 * S, tint if on else M.mix(tint, (40, 40, 46), 0.6), 5.0 * S)
    if on:
        im.alpha_composite(icon.filter(ImageFilter.GaussianBlur(5 * S)), ((w - 78) * S // 2, 60 * S))
    im.alpha_composite(icon, ((w - 78) * S // 2, 60 * S))
    d = ImageDraw.Draw(im)
    text(d, 12, 27, s.upper(), 22, INK if on else SOFT, "l", 0.8)
    d.ellipse([(w - 24) * S, 20 * S, (w - 11) * S, 33 * S], fill=(tint if on else (30, 30, 34)) + (255,))
    return im.convert("RGB")


def swap_cap(i):
    x0, y0, x1, y1 = M.swap_box(i)
    w, h = x1 - x0, y1 - y0
    im = cap(w, h, (62, 64, 74))
    d = ImageDraw.Draw(im)
    cx, cy, L = w / 2, h / 2, 13 if i == 3 else 10
    for dy, sg in ((-7, 1), (7, -1)):
        y = cy + dy
        d.line([((cx - L) * S, y * S), ((cx + L) * S, y * S)], fill=M.GOLD, width=3 * S)
        tip = cx + sg * (L + 4)
        d.polygon([(tip * S, y * S), ((tip - sg * 8) * S, (y - 6) * S), ((tip - sg * 8) * S, (y + 6) * S)], fill=M.GOLD)
    return im


def page(key, keys=None, glasses=()):
    """One plate. keys: {name: (box, cap at rest, cap lit)}."""
    pid = key.lower()
    rack = key in ("RACK", "TILES")
    look = "RACK" if rack else key
    tint = GOLD if rack else M.TINT[key]
    im = Image.new("RGBA", (M.W * S, M.H_ * S), M.PANEL + (255,))
    header(im, look)
    titles = ["GLOBAL", "MIX 1-4", "MIX 5-8", "SPLIT"] if rack else ["SHAPE", key.upper(), "MOVE", "FOLLOW"]
    tabs = [CREAM] * 4 if rack else [CREAM, tint, CREAM, CREAM]
    for i, (t, c) in enumerate(zip(titles, tabs)):
        frame(im, (M.COL_X[i], 64, M.COL_X[i] + M.COL_W, 622), t, c)
    if rack:
        frame(im, (180, 64, 840, 622), "THE CHAIN", tint)
        d = ImageDraw.Draw(im)
        y0, y1 = (y + M.TILE_H // 2 for y in M.TILE_Y)
        ym = M.TILE_Y[0] + M.TILE_H + 33
        path = [(186, y0), (834, y0), (834, ym), (186, ym), (186, y1), (834, y1)]
        for wid, col in ((11, (10, 10, 12)), (6, (150, 120, 70)), (2, (250, 220, 160))):
            d.line([(a * S, b * S) for a, b in path], fill=col, width=wid * S, joint="curve")
        text(d, 510, 586, "Tap a box to switch it, tap the arrows to swap two.", 22, SOFT, "m", 0.3, MEDIUM)
    else:
        frame(im, (180, 64, 840, 470), "%s CURVE" % key.upper(), tint)
        frame(im, (180, 478, 840, 622), "PEN", tint)
    knobs = cells(ImageDraw.Draw(im), look)
    im.convert("RGB").save(os.path.join(OUT, "print_%s.png" % pid))
    boxes = {}
    for name, (box, rest, lit) in (keys or {}).items():
        rest.save(os.path.join(OUT, "key_%s_%s.png" % (pid, name)))
        lit.save(os.path.join(OUT, "key_%s_%s_on.png" % (pid, name)))
        base = [list(c.getpixel((2, c.height // 2))) for c in (rest, lit)]
        boxes[name] = dict(box=box, off=base[0], on=base[1])
    return dict(id=pid, cells=knobs, glasses=list(glasses), keys=boxes)


def main():
    os.makedirs(OUT, exist_ok=True)
    rack = {}
    for i in range(7):
        rack["s%d" % i] = (M.swap_box(i), swap_cap(i), swap_cap(i))
    for par in ("Level", "Engage"):
        b = M.switch_box(par)
        rack["w" + par.lower()] = (b, word_cap(b, "OFF", False), word_cap(b, "ON", True))
    tiles = {}
    for i, s in enumerate(M.DEFAULT_ORDER):
        tiles[s.lower()] = (M.tile_box4(i), tile_cap(s, False), tile_cap(s, True))
    pages = [page("RACK", rack), page("TILES", tiles)]
    for s in M.SHAPERS:
        keys = {"p%d" % k: (M.pen_box(k), pen_cap(k, False), pen_cap(k, True)) for k in range(6)}
        keys["on"] = (M.ON_BOX, word_cap(M.ON_BOX, "OFF", False), word_cap(M.ON_BOX, "ON", True, M.TINT[s]))
        pages.append(page(s, keys, [(M.WX, M.WY, M.WX + M.WW, M.WY + M.WH)]))
    with open(os.path.join(OUT, "spec.json"), "w", encoding="utf-8") as f:
        json.dump(pages, f)
    print("panel_paint: %d pages" % len(pages))


if __name__ == "__main__":
    main()
