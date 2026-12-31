# Curvez

![Curvez](docs/screenshots/curvez.png)

Eight effects in a row for Akai MPC standalones, each one moved by a curve. By GreasyCratez. Pick a curve or draw one
with a finger, lock it to the MPC's tempo or start it from the hits in the sound, aim it at the lows, mids or highs, and
swap the order of the effects with a tap. All DSP, curves and artwork are our own.

## Quick start

1. Load Curvez as an insert. It starts as a pump on the beat (VOLUME).
2. On **RACK** turn up another effect, for example Time: the loop drops to half speed.
3. Open that effect's page, turn **Curve**, or draw in the window.

## RACK

- **Speed** (all curves slower or faster), **Depth** (how far all curves move), **Mix**, **Output**.
- One Mix knob for each effect. All eight are ready; turning one up brings it in.
- The boxes show the order of the chain. Tap a box to switch it, tap the arrows between two boxes to swap them.
- **Low Split** and **High Split** set where lows, mids and highs divide. **Level** keeps the loudness near the input's.
  **Engage** bypasses everything.

## The eight effects

| Effect | What the curve moves | Its own knobs |
|---|---|---|
| TIME | where in the last moments you listen: half speed, tape stop, repeats, reverse, scratch | Range, Wow, Tone, Spread, Feedback |
| DRIVE | the drive, 10 styles, 4x oversampled | Style, Drive, Grip, Push, Tone |
| NOISE | one of 12 noises made in code, following your sound | Type, Level, Low Cut, High Cut, Stereo |
| FILTER | the cutoff of 16 filters: low, high and band passes, ladder, acid, comb, phasers, vowels and more | Type, Cutoff, Reso, Spread, Res Mod |
| CRUSH | bits, sample rate, or both | Bits, Rate, Crunch, Aim, Soft |
| VOLUME | the level: pumps, gates, tremolo, plus a compressor and a transient shaper | Trim, Squeeze, Punch, Body, Stereo |
| PAN | the position, by level or by delay | Center, Haas, Haas Time, Law, Trim |
| WIDTH | the stereo width; Space makes mono sounds wide and still adds up to mono | Width, Mono Below, Space, Trim, Air |

Every effect's page has the same three other columns:

- **Curve** (35 shapes, 27 on TIME; the first is your own drawing), **Length** (musical lengths with triplets and dotted
  values, and audio-rate speeds for ringing, buzzing sounds), **Shift**, **Smooth**.
- **Depth** (negative turns the curve over), **Mix**, **Band** (the part of the sound it works on; the rest passes by),
  **Run**: Loop follows the MPC's clock, Hit plays the curve once for every hit, Hit Loop restarts it on every hit.
- **Env** (how much the loudness of the sound moves the effect as well), **Attack**, **Release**.

**Drawing:** touch the window. The first touch takes a copy of the curve you see and switches Curve to Drawn. The six keys
under it choose the pen: Free, Step (sixteen steps), Fall, Rise and Arc (eight at a time), and Clear (the next touch on the
window makes the curve flat). Each effect keeps its own drawing, and it is saved with the project.

## BENT

Our addition: the box after a circuit bender. Loop (output into input, only while you play), Drift (the curves wander off
the beat), Skip (the position slips), Step (coarse curves), Cross (every effect follows its neighbour's curve), Leak (the
sound shakes its own curves), Patch (Stock, Reverse, Flip) and BEND, which switches it all in.

Q-Links follow the columns, top to bottom, on every page. 41 programs, from Fresh Curvez to four Bent ones.

## Install

Copy the folder `GreasyCratez - VST - Curvez` into a `VST2 Plugins` folder at the top of an MPC drive. The MPC must run
MPC OS 3.10.1 or later with External plugins enabled (Preferences → Enhancements (Beta) → Enable Enhancements and
External Plugin Support).

## MPC Sample (Knob FX)

Curvez runs there as a Knob FX (firmware 1.4.0 or later; MIDI Config → Dev Enhancements (Beta), then Custom Plug-In
Support), installed through the microSD card in SD Card Access mode. These six knobs are all there is on it:

| Knob | Normal | SHIFT |
|---|---|---|
| 1 | Pump (VOLUME mix) | Filter |
| 2 | Time (half speed) | Drive |
| 3 | Mix | Speed |

Program 0 on the MPC Sample: engaged, pumping on the beat.

## Good to know

- Effects get no MIDI on the MPC, so curves start from the clock or from hits in the sound, not from notes.
- One curve per effect, aimed at one band.
- TIME can only play what it has already heard. A curve that runs ahead of the present is held at the present.

## Status

- **0.3.0 was tested on an MPC Key 61** (MPC OS 3.11.0.12), 2026-12-31 (0.2.1 on 2026-12-25). Not tried on a 64-bit MPC or on an MPC Sample.
- The DSP, stress and screen tests, host_sim, the validator, and the level, preset, logo and Knob FX checks pass on the PC.
  Programs sit within -4.7 .. +0.9 dB of the input; the wet check has 0 FAIL and 2 WARN.
- **CPU:** host_sim measures about 0.4 % of one PC core. With all eight effects on and every setting changing at once, the
  PC runs it about 28 times faster than real time. The MPC's ARM core is many times slower and the load there has not been
  measured, so treat all eight at full tilt as heavy.

## Changes

- **0.3.0**: a new look for RACK and the eight effect pages: a rendered panel with walnut sides, titled Q-Link columns and raised keys.
  Sound, controls and Q-Links are unchanged.
- **0.2.1** (2026-12-25): a small internal fix (only the filled part of each audio block is copied). Nothing you can hear or see changes.
- **0.2.0**: plain black knobs with a white line instead of the gold ones, and a calm slate background instead of graphite and
  wood. Sound, parameters, Q-Links, touch areas and saved projects are unchanged.
- **0.1.1** (2026-12-24): the eight curve pictures are 16,200 px tall instead of 17,280, under the 16,384 px the MPC can load. Same sound,
  parameters and saved projects.
- **0.1.0** (2026-12-20): first release.

## Build

From the SDK root: `python plugins/Curvez/tools/build_all.py` (tests, native build, skin, arm32 + arm64, host_sim, zip).
Demos of every program: build `tests/render_demos.cpp` (see its header) and run it. Design notes:
[docs/DESIGN.md](docs/DESIGN.md).

## Contact

Found a bug? Open an issue here with the plugin version, your MPC model and MPC OS version.
Anything else: [support@greasy.wtf](mailto:support@greasy.wtf). New releases and announcements:
[Discord](https://greasy.wtf/discord). Made something with it? We love being tagged:
[X @GreasyCratez](https://x.com/GreasyCratez) · [Instagram @greasy.wtf](https://instagram.com/greasy.wtf) ·
[Reddit u/GreasyCratez](https://www.reddit.com/user/GreasyCratez/),
or post it in #show-and-tell on [Discord](https://greasy.wtf/discord).
All GreasyCratez plugins: [greasy.wtf/cratez](https://greasy.wtf/cratez) and [mpcplug.com](https://mpcplug.com).
The plugins are free. [Leave a tip](https://ko-fi.com/greazy).

## Licence

MIT, Copyright (c) 2026 GreasyCratez. Fonts in `tools/fonts/` are under their own OFL / free licences (files beside them).
The DSP is our own (no third-party code).
