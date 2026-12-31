# Curvez: design notes

A chain of curve-driven effects, a well-known idea in desktop plugins, built from scratch for the MPC. The code, the art,
the curves, the programs and the noises are all our own; nothing is sampled.

## Signal flow

in → (BENT Loop) → place 1 … place 8 → Mix with the untouched sound → Level guard → Output → ceiling (0.95) → out

A place: split into lows / mids / highs if Band asks for it → the effect, moved by its curve → Mix → the other part back.

## Decisions

- **Curves are pieces with exact hard edges**, not a smoothed table. TIME reads them in double precision, because its
  height is a tape position: a rounded slope would be out of tune (Half Speed puts 440 Hz on 220 Hz, other tones below
  -160 dB). The other shapers read a 2048-point table with optional smoothing.
- **TIME jumps by crossfade**: a hard edge starts a new playback head and fades the old one out, so stutters do not click.
  The memory is about 20 seconds; longer loops at slow tempos are held at that.
- **DRIVE is 4x oversampled and level-matched** per style, so a style is judged by its sound and not by its volume. Its
  dry part goes through the same filters, so Mix does not comb.
- **The band split adds up flat** (Linkwitz-Riley with the upper crossover's all-pass on the lows; within 0.04 dB).
- **Hits instead of MIDI.** Effects get no MIDI on the MPC, so Run = Hit listens for hits. A curve that plays once does not
  blend its end into its start, or it would rest half open.
- **Env without a threshold**: the follower ranges itself to the loudness of the material.
- **Level** slowly holds the output near the input; it is slow enough to leave the pump alone.
- **One curve per effect, aimed at one band**, not one curve for each band. That would mean 24 curve pages and three times
  the filters on a small ARM core. Two effects on different bands cover most uses.
- **Changing order, band or type** closes the effect for a few milliseconds, changes it and opens it again.
- **Audio-rate speeds up to 5.24 kHz (and Speed up to 32x)**: effective shaper rate is clamped at min(5.24 kHz, fs/4). Above 250 Hz, DRIVE, FILTER and CRUSH switch from 8-sample sub-blocks to per-sample modulation so high rates do not alias; above 500 Hz the two-pole `ease()` de-clicker is bypassed so modulation depth stays flat; TIME scales its crossfade window and jump threshold at high speeds to avoid head thrashing.

## The look (0.2.0)

- A rendered slate panel (0.3.0): walnut sides, one titled frame per Q-Link column, a dark window under every knob, raised
  keys and effect boxes. Same colours as before; still no gold knobs.
- `tools/panel_paint.py` draws the print, `tools/render_plates.py` bakes it in Blender into `tools/plates/` (kept in the
  project, so a build needs no Blender; add `--cpu` if the graphics card runs out of memory), and `tools/make_skin.py` cuts
  the skin from the plates. After changing print or geometry, run all three. BENT is drawn by `tools/bent_board.py`.
- Everything else is as in 0.1.1: the colours, the layout, the keys and the pages. Each effect keeps its own colour.

## The screen

- The window: 64 film-strip pictures bound to display parameters, an XYPad with the playhead as its puck and a clear XYPad
  on top that takes the finger.
- A screen thread (started in `VSTPluginMain`, stopped in `effClose`) turns pen positions into points, taps into swaps and
  curves into pictures. It announces at most 12 picture values every 20 ms, plus the playheads at 12.5 a second, and nothing
  in silence: a flood of announcements is what froze the screen in an earlier plugin.
- Pen movements are noted as the host sends them (a small lock-free ring filled in `setParameter`), because a look every
  20 ms missed the start of fast strokes. x and y come separately and are paired again. A program or a project that is being
  loaded makes the thread start afresh instead of reading it as a finger.
- The tiles: each place holds eight buttons, one visible, chosen by the place's parameter (`IndexedEnabling`).

## Parameters (712)

0-7 globals · 8-143 eight shapers of 17 (On, Mix, Curve, Length, Shift, Smooth, Depth, Band, Run, Env, Attack, Release, five
of its own) · 144-151 places · 152-158 swap keys · 159 pen · 160-175 pen positions · 176-183 BENT · 184-199 playheads ·
200-711 pictures. The drawn curves themselves are saved as extra state, in 16 bits.

## Open

0.1.0 was released on 2026-12-20 as tested on the MPC Key 61. The CPU load on the MPC has not been measured, so the figures
in the README are from the PC.
