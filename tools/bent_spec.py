"""bent_spec.py - Curvez's BENT page: the curve board after a circuit bender got to it (drawn by tools/bent_board.py, the
family's shared board; this file only says what is on Curvez's board).

The board: a beat clock drives an address counter, the counter walks through the curve ROM, a ladder turns the bytes into a
control voltage, and that drives the eight effects. The bends:
  LOOP    a wire from the output back to the input             -> the chain eats its own tail (only while you play)
  DRIFT   the counter's timing capacitor warmed by a finger    -> every curve wanders off the beat on its own
  SKIP    the counter's load pin scratched                     -> every 1/16 the position may slip back or ahead
  STEP    ladder resistors lifted                              -> the curves come out in a few coarse steps
  CROSS   two control lines crossed                            -> every effect follows its neighbour's curve
  LEAK    the audio touches the control voltage                -> the sound shakes its own curves
  PATCH   three taped jumpers on the ROM                       -> Stock, Reverse (read backwards), Flip (upside down)
  BEND    the toggle that switches all of it in (down = the stock box)
Wine-red solder mask, a loop of roller coaster in the copper, REV GC-96.

Q-Links in COLUMNS (the house direction): left column (bank 1) Loop, Drift, Skip, Step; right column (bank 2) Cross, Leak,
Patch, BEND.
"""
import math

import bent_board as bb

# ---- Curvez's own mascot (added to the shared board's tables at import)
_mascot_mask = bb.mascot_mask


def _coaster_mask(kind, x, y, s=1.0):
    """A roller coaster: a track with a loop in it, on posts, and a car going over the top."""
    if kind != "coaster":
        return _mascot_mask(kind, x, y, s)
    from PIL import Image, ImageDraw
    m = Image.new("L", (bb.W * bb.K, bb.H * bb.K), 0)
    d = ImageDraw.Draw(m)
    K = bb.K

    def pt(a, b):
        return ((x + a * s) * K, (y + b * s) * K)

    def line(pts, w):
        d.line([pt(*p) for p in pts], fill=255, width=int(w * s * K), joint="curve")
    track = [(-6, 40)]
    track += [(8 + 60 * t, 40 + 92 * (t * t * (3 - 2 * t))) for t in [i / 30 for i in range(31)]]        # the first drop
    cx, cy, r = 92, 90, 42
    track += [(cx + r * math.sin(a), cy + r * math.cos(a)) for a in [-0.35 + i * (2 * math.pi + 0.7) / 70 for i in range(71)]]
    track += [(116 + 64 * t, 132 - 66 * (t * t * (3 - 2 * t)) + 22 * math.sin(math.pi * t)) for t in [i / 30 for i in range(31)]]
    for a, b in ((8, 42), (24, 60), (150, 118), (172, 78)):                                              # posts
        line([(a, b), (a, 148)], 4)
    line([(-8, 148), (190, 148)], 5)
    line(track, 8)
    d.rounded_rectangle([*pt(78, 26), *pt(108, 44)], radius=int(5 * s * K), fill=255)                     # the car
    for a in (86, 100):
        d.ellipse([*pt(a - 5, 12), *pt(a + 5, 24)], fill=255)
    return m, [], []


bb.mascot_mask = _coaster_mask
bb.MASKS["wine"] = dict(sub=(34, 10, 18), pour=(88, 26, 44), hi=(108, 36, 56), hi2=(140, 58, 80), hatch=(130, 52, 74),
                        panel=(20, 6, 11), line=(240, 218, 210), dim=(230, 200, 196), edge=(20, 5, 10), bevel=(124, 50, 70))

# ---- the two-column layout (registered into the shared board at import) --------------------------------------
COL_X = (40, 962)                 # left / right column of panels
ROW_Y = (44, 186, 328, 470)       # the four panels of a column, top to bottom


def _slot_box(row, col):
    return COL_X[row], ROW_Y[col], bb.SLOT_W, bb.SLOT_H


def _qlink_rects():
    return ["%d %d %d %d" % (x - 6, ROW_Y[0] - 6, bb.SLOT_W + 12, ROW_Y[3] + bb.SLOT_H - ROW_Y[0] + 12) for x in COL_X]


bb.slot_box = _slot_box
bb.qlink_rects = _qlink_rects
bb.SLOT_X = list(COL_X)
_control_layout = bb.control_layout


def _layout_50(ctl, row, col):
    """The PATCH segments at 50 px tall (the shared board draws them 40 px, under the 48 px touch minimum)."""
    out = _control_layout(ctl, row, col)
    for wd in out:
        if wd["kind"] == "bseg":
            wd["y"] -= 3
            wd["h"] = 50
    return out


bb.control_layout = _layout_50


def qlink_columns(spec):
    """The two Q-Link banks as columns, top to bottom (parameter names)."""
    return [[c["param"] for c in spec["top"]], [c["param"] for c in spec["bottom"]]]


LPAD = bb.SLOT_W + 14
RPAD = -14


def lpad(k):
    return (COL_X[0] + LPAD, ROW_Y[k] + bb.SLOT_H + 14)


def rpad(k):
    return (COL_X[1] + RPAD, ROW_Y[k] - 14)


# ---- the parts -------------------------------------------------------------------------------------------------
CLK = (450, 104)         # the beat clock
CNT = (450, 216)         # the address counter (DRIFT, SKIP)
ROM = (660, 160)         # the curve ROM (PATCH)
DAC = (660, 300)         # the ladder's latch
LAD = (552, 388)         # the ladder itself (STEP)
VCA = (840, 300)         # the eight effects' control inputs (CROSS, LEAK)
OUT = (840, 420)         # output amp (LOOP)
CAP = (366, 250)         # the timing capacitor


def parts(d, lyr):
    _ = lyr
    bb.dip(d, CLK[0], CLK[1], 8, 100, 38, ["BEAT CLOCK"], print_size=12)
    bb.silk_text(d, (CLK[0] - 54, CLK[1] - 46), "U1", 13)
    bb.dip(d, CNT[0], CNT[1], 14, 130, 44, ["ADDRESS", "COUNTER"], print_size=12)
    bb.silk_text(d, (CNT[0] + 72, CNT[1] - 26), "U2", 13)
    bb.dip(d, ROM[0], ROM[1], 14, 170, 70, ["CURVE ROM", "64 x 8"], print_size=15)
    bb.silk_text(d, (ROM[0] - 106, ROM[1] - 30), "U3", 14)
    bb.dip(d, DAC[0], DAC[1], 14, 150, 44, ["OCTAL LATCH"], print_size=12)
    bb.silk_text(d, (DAC[0] - 98, DAC[1] - 14), "U4", 14)
    for i in range(4):
        bb.resistor(d, LAD[0] + i * 58, LAD[0] + i * 58 + 46, LAD[1] + (i % 2) * 30)
    bb.silk_text(d, (LAD[0] - 34, LAD[1] + 34), "R-2R", 12)
    bb.dip(d, VCA[0], VCA[1], 14, 130, 44, ["OCTAL VCA"], print_size=12)
    bb.silk_text(d, (VCA[0] - 64, VCA[1] - 50), "U5", 13)
    bb.dip(d, OUT[0], OUT[1], 8, 90, 38, ["OUT AMP"], print_size=12)
    bb.silk_text(d, (OUT[0] + 52, OUT[1] - 12), "U6", 13)
    bb.electrolytic(d, CAP[0], CAP[1], 18, "4u7", col=(24, 34, 84))
    bb.crystal(d, 600, 70, "96.00")


def on_tape(d, lyr):
    _ = lyr
    for x, label, col in ((640, "STK", (30, 60, 140)), (724, "REV", (220, 110, 40)), (808, "FLP", (200, 60, 50))):
        bb.film_box(d, x, 540, 46, 24, label, col)
        bb.leads(d, (x - 12, 552), (x - 16, 564), 2)
        bb.leads(d, (x + 12, 552), (x + 16, 564), 2)


PRODUCT = "Curvez"
TABS = ["RACK", "TIME", "FILTER", "CRUSH", "PAN", "BENT"]
ACTIVE = 5
DEMO = {"Loop": (0.30, "30 %"), "Drift": (0.55, "55 %"), "Skip": (0.0, "0 %"), "Step": (0.4, "40 %"),
        "Cross": (0.6, "60 %"), "Leak": (0.0, "0 %"), "Patch": (0, ""), "Bend": (1, "")}


def _knob(param, pad, to):
    left = pad[0] < 600
    return dict(kind="knob", param=param, name=param, pad_dx=LPAD if left else RPAD, to=to, path=bb.route_hv(pad, to))


SPEC = dict(
    mask="wine",
    title="CURVEZ",
    rev="REV GC-96",
    mascot=("coaster", 356, 452, 0.72),
    seed=96,
    top=[
        dict(_knob("Loop", lpad(0), (CLK[0] - 40, CLK[1] + 20)), path=[lpad(0), (392, 170), (410, 152), (CLK[0] - 40, CLK[1] + 20)]),
        dict(_knob("Drift", lpad(1), (CAP[0], CAP[1] + 18)), path=[lpad(1), (350, 312), (366, 296), (CAP[0], CAP[1] + 18)]),
        dict(_knob("Skip", lpad(2), (CNT[0], CNT[1] + 22)), path=[lpad(2), (434, 454), (450, 438), (CNT[0], CNT[1] + 22)]),
        dict(_knob("Step", lpad(3), (LAD[0] + 104, LAD[1] + 30)), path=[lpad(3), (500, 596), (528, 568), (528, 470), (656, 470), (LAD[0] + 104, LAD[1] + 30)]),
    ],
    bottom=[
        dict(_knob("Cross", rpad(0), (VCA[0] + 40, VCA[1] - 22)), path=[rpad(0), (896, 30), (880, 46), (VCA[0] + 40, VCA[1] - 22)]),
        dict(_knob("Leak", rpad(1), (VCA[0] + 60, VCA[1] - 22)), path=[rpad(1), (916, 172), (900, 188), (VCA[0] + 60, VCA[1] - 22)]),
        dict(kind="seg", param="Patch", name="Patch", options=["Stock", "Reverse", "Flip"]),
        dict(kind="toggle", param="Bend", name="BEND"),
    ],
    traces=[
        [(CLK[0], CLK[1] + 20), (CNT[0], CNT[1] - 24)],
        [(600, 82), (600, 104), (CLK[0] + 52, CLK[1])],
        [(CNT[0] + 66, CNT[1]), (548, CNT[1]), (548, ROM[1]), (ROM[0] - 86, ROM[1])],
        [(DAC[0] + 78, DAC[1]), (VCA[0] - 68, VCA[1])],
        [(VCA[0], VCA[1] + 24), (OUT[0], OUT[1] - 20)],
        [(LAD[0] + 220, LAD[1] + 30), (OUT[0] - 46, OUT[1])],
    ] + [[(ROM[0] - 60 + i * 20, ROM[1] + 36), (ROM[0] - 60 + i * 20, DAC[1] - 24)] for i in range(7)],
    parts=parts,
    tape=[(724, 544, 262, 46, 0.8, 90), (CAP[0] + 6, CAP[1] + 36, 74, 24, -5.0, 18)],
    on_tape=on_tape,
    wires=[
        ((OUT[0] + 30, OUT[1] - 20), (940, 350), (760, 20), (CLK[0] + 34, CLK[1] - 20), (240, 200, 40)),        # LOOP
        ((VCA[0] - 40, VCA[1] - 22), (790, 200), (900, 220), (VCA[0] + 20, VCA[1] - 22), (90, 200, 120)),       # CROSS
        ((ROM[0] + 60, ROM[1] + 36), (780, 250), (770, 330), (VCA[0] - 20, VCA[1] + 22), (236, 236, 236)),      # CROSS
    ],
    leads=[],
    glue=[(CAP[0], CAP[1], 26, 22)],
    kapton=[(DAC[0] - 30, DAC[1] + 34, 56, 14, 5, 21)],
    notes=[
        (346, 336, "warm it up", 18, -3),
        (690, 450, "legs lifted", 18, 2),
        (766, 70, "out into in", 18, -3),
        (640, 500, "read it backwards", 19, -2, bb.PAINT_RED),
    ],
    arrows=[],
    skulls=[(1150, 120, 10)],
    stars=[(356, 60), (944, 440)],
    tag=(856, 480),
    legend=(360, 590),
)
