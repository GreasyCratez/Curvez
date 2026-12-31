"""Engraved white pointer line for rendered 3D knobs (house asset, first used on Grudgez 2026-12-14).

The knob body stays in the background render; this draws only the pointer as a film strip that sits on top of it:
a white-filled groove cut into the knob's top, with a shadow on the groove wall that faces the light and a thin
highlight on the far lip. The light stays fixed on screen while the line turns, which is what makes it read as cut
into the knob rather than painted over it.

Use from a plugin's make_skin.py:

    sys.path.insert(0, r"<sdk>/plugins/GreasyCratez-Handbook/shared")
    from knob_indent_line import indent_line_strip
    strip = indent_line_strip(size, frames, centre, ax, ay)          # PIL RGBA, size x size*frames

Coordinates are in the cell's own pixels. `centre` is the knob top's centre; `ax` / `ay` are the projected knob-plane
axes (one radius long: ax points right, ay points UP on the knob), so a knob seen at an angle gets a line that turns
in perspective. For a knob seen straight on: centre=(s/2, s/2), ax=(r, 0), ay=(0, -r).
Frame 0 is fully anticlockwise, the last frame fully clockwise, over `sweep` degrees centred on 12 o'clock.
"""
import math

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

PAINT = (238, 236, 230)          # the fill: an off-white like real knob paint, not pure white


def _shift(a, dx, dy):
    out = np.zeros_like(a)
    h, w = a.shape
    xs, xd = (slice(0, w - dx), slice(dx, w)) if dx >= 0 else (slice(-dx, w), slice(0, w + dx))
    ys, yd = (slice(0, h - dy), slice(dy, h)) if dy >= 0 else (slice(-dy, h), slice(0, h + dy))
    out[yd, xd] = a[ys, xs]
    return out


def indent_line_frame(size, ang, centre, ax, ay, rho=(0.30, 0.78), width=0.085, drop=(0.0, 0.0),
                      light=(-1.0, -1.0), depth=1.3, paint=PAINT, ss=4):
    """One frame at angle `ang` (radians, 0 = 12 o'clock, positive = clockwise). width is in knob radii; drop is a
    screen vector (pixels) the line sinks by at rho=1, to follow a domed top (grows with rho squared); depth is the
    groove's apparent depth in screen pixels."""
    c, ex, ey, dr = (np.asarray(v, float) for v in (centre, ax, ay, drop))
    S = size * ss
    ux, uy = math.sin(ang), math.cos(ang)
    nx, ny = uy, -ux

    def px(r, w):
        v = c + ex * (r * ux + w * nx) + ey * (r * uy + w * ny) + dr * r * r
        return (v[0] * ss, v[1] * ss)

    hw = width / 2.0
    pts = [px(rho[0] + t * (rho[1] - rho[0]), hw) for t in np.linspace(0, 1, 12)]
    pts += [px(rho[1] + hw * math.sin(a), hw * math.cos(a)) for a in np.linspace(0, math.pi, 14)]       # round end
    pts += [px(rho[1] - t * (rho[1] - rho[0]), -hw) for t in np.linspace(0, 1, 12)]
    pts += [px(rho[0] - hw * math.sin(a), -hw * math.cos(a)) for a in np.linspace(0, math.pi, 14)]      # round start
    mi = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mi).polygon(pts, fill=255)
    m = np.asarray(mi.filter(ImageFilter.GaussianBlur(ss * 0.35)), np.float32) / 255.0

    ln = math.hypot(*light)
    lx, ly = light[0] / ln, light[1] / ln
    d = max(1, int(round(depth * ss)))
    away = _shift(m, int(round(-lx * d)), int(round(-ly * d)))      # the groove moved away from the light
    toward = _shift(m, int(round(lx * d * 0.6)), int(round(ly * d * 0.6)))
    wall = np.clip(m - away, 0, 1)                                    # inside, on the edge nearest the light: in shadow
    lip = np.clip(away - m, 0, 1)                                     # outside, on the far edge: catches the light
    rim = np.clip(toward - m, 0, 1)                                   # outside, near edge: the cut's dark edge

    def soft(a, r):
        return np.asarray(Image.fromarray((a * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r)),
                          np.float32) / 255.0

    wall, lip, rim = soft(wall, ss * 0.6), soft(lip, ss * 0.5), soft(rim, ss * 0.4)

    # paint: off-white, darkened by the wall shadow and a little toward the far end of the groove floor
    shade = np.clip(1.0 - 0.70 * wall, 0.25, 1.0)
    rgb = np.stack([np.full((S, S), ch, np.float32) for ch in paint], -1) * shade[..., None]
    a_paint = m

    # composite paint over the rim (black) and lip (white), premultiplied
    out_rgb = np.zeros((S, S, 3), np.float32)
    out_a = np.zeros((S, S), np.float32)
    for col, a in (((0, 0, 0), rim * 0.55), ((255, 255, 255), lip * 0.42)):
        out_rgb = out_rgb * (1 - a[..., None]) + np.array(col, np.float32) * a[..., None]
        out_a = out_a + a * (1 - out_a)
    out_rgb = out_rgb * (1 - a_paint[..., None]) + rgb * a_paint[..., None]
    out_a = a_paint + out_a * (1 - a_paint)
    safe = np.where(out_a > 1e-4, out_a, 1)
    img = np.dstack([np.clip(out_rgb / safe[..., None] * (out_a[..., None] > 1e-4), 0, 255), out_a * 255])
    big = Image.fromarray(img.astype(np.uint8), "RGBA")
    # premultiplied resize so the transparent edge does not go dark
    pre = Image.fromarray(np.dstack([img[..., :3] * out_a[..., None], img[..., 3]]).astype(np.uint8), "RGBA")
    small = np.asarray(pre.resize((size, size), Image.LANCZOS), np.float32)
    al = small[..., 3:] / 255.0
    rgbs = np.where(al > 1e-3, small[..., :3] / np.maximum(al, 1e-3), 0)
    del big
    return Image.fromarray(np.dstack([np.clip(rgbs, 0, 255), small[..., 3]]).astype(np.uint8), "RGBA")


def indent_line_strip(size, frames, centre, ax, ay, sweep=300.0, **kw):
    """The whole film strip (size x size*frames), frame 0 fully anticlockwise."""
    strip = Image.new("RGBA", (size, size * frames), (0, 0, 0, 0))
    for fi in range(frames):
        ang = math.radians(-sweep / 2 + sweep * fi / max(1, frames - 1))
        strip.paste(indent_line_frame(size, ang, centre, ax, ay, **kw), (0, fi * size))
    return strip


if __name__ == "__main__":       # quick look: a straight-on sample strip
    import sys
    s = 128
    indent_line_strip(s, 9, (s / 2, s / 2), (50, 0), (0, -50)).save(sys.argv[1] if len(sys.argv) > 1 else "sample.png")
