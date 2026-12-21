// cvz_params.h - Curvez: parameter order, names and choices (shared by the plugin, the programs and the tests).
// SPDX-License-Identifier: MIT
#pragma once

namespace cvz {

enum Shaper { kTime, kDrive, kNoise, kFilter, kCrush, kVolume, kPan, kWidth, kNumShapers };
constexpr const char* kShaperNames[kNumShapers] = { "Time", "Drive", "Noise", "Filter", "Crush", "Volume", "Pan", "Width" };

// The order is permanent once released: append only.
enum Global { kOutput, kSpeed, kDepthAll, kMixAll, kLowSplit, kHighSplit, kLevel, kEngage, kNumGlobal };
enum Field {
    fOn, fMix, fCurve, fLength, fShift, fSmooth, fDepth, fBand, fRun, fEnv, fAttack, fRelease,
    fA, fB, fC, fD, fE,                          // the shaper's own five (fE sits under Env / Attack / Release)
    kNumFields
};
constexpr int P(int shaper, int field) { return kNumGlobal + shaper * kNumFields + field; }

enum After {
    kSlot0 = kNumGlobal + kNumShapers * kNumFields,   // which shaper sits in place 1..8
    kSwap0 = kSlot0 + kNumShapers,                    // seven keys between the tiles
    kPen = kSwap0 + kNumShapers - 1,
    kPenX0,                                           // x, y per shaper: where the finger is
    kBent0 = kPenX0 + 2 * kNumShapers,
    kLoop = kBent0, kDrift, kSkip, kStep, kCross, kLeak, kPatch, kBend,
    kNumSound,                                        // below here: display only, written by the plugin
    kPhase0 = kNumSound,                              // playhead position and height per shaper
    kCol0 = kPhase0 + 2 * kNumShapers,                // 64 columns of the curve per shaper
    kPoints = 64,
    kNumParams = kCol0 + kNumShapers * kPoints
};

constexpr int kNumLengths = 25;
struct Len { const char* name; float beats; float hz; };     // beats < 0: that many bars; hz > 0: free running
constexpr Len kLengths[kNumLengths] = {
    { "1/128", 0.03125f, 0 }, { "1/64", 0.0625f, 0 }, { "1/32", 0.125f, 0 }, { "1/16T", 1.0f / 6.0f, 0 }, { "1/16", 0.25f, 0 },
    { "1/8T", 1.0f / 3.0f, 0 }, { "1/8", 0.5f, 0 }, { "1/4T", 2.0f / 3.0f, 0 }, { "1/8.", 0.75f, 0 }, { "1/4", 1.0f, 0 },
    { "1/2T", 4.0f / 3.0f, 0 }, { "1/4.", 1.5f, 0 }, { "1/2", 2.0f, 0 }, { "1 Bar", -1.0f, 0 }, { "2 Bars", -2.0f, 0 },
    { "4 Bars", -4.0f, 0 }, { "8 Bars", -8.0f, 0 }, { "55 Hz", 0, 55 }, { "110 Hz", 0, 110 }, { "220 Hz", 0, 220 },
    { "440 Hz", 0, 440 }, { "880 Hz", 0, 880 }, { "1.76 kHz", 0, 1760 }, { "3.52 kHz", 0, 3520 }, { "5.24 kHz", 0, 5240 } };
enum LenIx { L128, L64, L32, L16T, L16, L8T, L8, L4T, L8D, L4, L2T, L4D, L2, L1B, L2B, L4B, L8B, L55, L110, L220, L440, L880, L1760, L3520, L5240 };

constexpr const char* kBandNames[] = { "Full", "Low", "Mid", "High", "Low+Mid", "Mid+High" };
constexpr const char* kRunNames[] = { "Loop", "Hit", "Hit Loop" };
constexpr int kNumSpeeds = 8;
constexpr const char* kSpeedNames[kNumSpeeds] = { "1/4 x", "1/2 x", "1 x", "2 x", "4 x", "8 x", "16 x", "32 x" };
constexpr float kSpeeds[kNumSpeeds] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f };
constexpr const char* kPenNames[] = { "Free", "Step", "Fall", "Rise", "Arc", "Clear" };
enum Pen { penFree, penStep, penFall, penRise, penArc, penClear, kNumPens };
constexpr const char* kPatchNames[] = { "Stock", "Reverse", "Flip" };

constexpr const char* kRangeNames[] = { "Loop", "20 ms", "10 ms", "2.5 ms" };
constexpr const char* kDriveNames[] = { "Tube", "Clip", "Velvet", "Razor", "Octave", "Rectify", "Skew", "Sine Fold", "Tri Fold", "Shatter" };
constexpr const char* kNoiseNames[] = { "White", "Pink", "Brown", "Vinyl", "Tape", "Cassette", "Rain", "Wind", "Hum", "Static", "Machine", "Breath" };
constexpr const char* kFilterNames[] = { "Low 12", "Low 24", "Ladder", "Acid", "High 12", "High 24", "High Dirt", "Band 12",
                                         "Band 24", "Notch", "Peak", "Phaser 4", "Phaser 8", "Jet", "Comb", "Vowel" };
constexpr const char* kAimNames[] = { "All", "Bits", "Rate", "Crunch" };
constexpr const char* kLawNames[] = { "Balance", "Combined" };
constexpr int kNumDrive = 10, kNumNoise = 12, kNumFilter = 16;

// --- what every knob is: range, default and how it is written ------------------------------------------------------
enum Kind { kdPct, kdBi, kdDb, kdMs, kdHz, kdHzOff, kdSt, kdBits, kdSwitch, kdChoice };
struct Def { const char* id; const char* name; Kind kind; float lo, hi, def; const char* const* names; int count; };

constexpr Def kGlobalDef[kNumGlobal] = {
    { "output", "Output", kdDb, -24, 12, 0, nullptr, 0 },
    { "speed", "Speed", kdChoice, 0, kNumSpeeds - 1, 2, kSpeedNames, kNumSpeeds },
    { "depth", "Depth", kdPct, 0, 100, 100, nullptr, 0 },
    { "mix", "Mix", kdPct, 0, 100, 100, nullptr, 0 },
    { "lowsplit", "Low Split", kdHz, 40, 1000, 160, nullptr, 0 },
    { "highsplit", "High Split", kdHz, 1000, 12000, 2500, nullptr, 0 },
    { "level", "Level", kdSwitch, 0, 1, 1, nullptr, 0 },             // holds the loudness of the input (only turns down)
    { "engage", "Engage", kdSwitch, 0, 1, 1, nullptr, 0 } };

// On .. Release: the same for every shaper; the defaults that differ are in kStart.
constexpr Def kCommonDef[fA] = {
    { "on", "On", kdSwitch, 0, 1, 1, nullptr, 0 },
    { "mix", "Mix", kdPct, 0, 100, 0, nullptr, 0 },
    { "curve", "Curve", kdChoice, 0, 0, 0, nullptr, 0 },
    { "length", "Length", kdChoice, 0, kNumLengths - 1, L1B, nullptr, kNumLengths },
    { "shift", "Shift", kdPct, 0, 100, 0, nullptr, 0 },
    { "smooth", "Smooth", kdPct, 0, 100, 10, nullptr, 0 },
    { "depth", "Depth", kdBi, -100, 100, 100, nullptr, 0 },
    { "band", "Band", kdChoice, 0, 5, 0, kBandNames, 6 },
    { "run", "Run", kdChoice, 0, 2, 0, kRunNames, 3 },
    { "env", "Env", kdBi, -100, 100, 0, nullptr, 0 },
    { "attack", "Attack", kdMs, 0.5f, 500, 8, nullptr, 0 },
    { "release", "Release", kdMs, 10, 2000, 160, nullptr, 0 } };

constexpr Def kOwnDef[kNumShapers][5] = {
    { { "range", "Range", kdChoice, 0, 3, 0, kRangeNames, 4 }, { "wow", "Wow", kdPct, 0, 100, 0, nullptr, 0 },
      { "tone", "Tone", kdBi, -100, 100, 0, nullptr, 0 }, { "spread", "Spread", kdPct, 0, 100, 0, nullptr, 0 },
      { "feedback", "Feedback", kdPct, 0, 95, 0, nullptr, 0 } },
    { { "style", "Style", kdChoice, 0, 9, 0, kDriveNames, 10 }, { "drive", "Drive", kdDb, 0, 36, 18, nullptr, 0 },
      { "grip", "Grip", kdPct, 0, 100, 0, nullptr, 0 }, { "push", "Push", kdBi, -100, 100, 0, nullptr, 0 },
      { "tone", "Tone", kdBi, -100, 100, 0, nullptr, 0 } },
    { { "type", "Type", kdChoice, 0, 11, 4, kNoiseNames, 12 }, { "level", "Level", kdPct, 0, 100, 50, nullptr, 0 },
      { "lowcut", "Low Cut", kdHz, 20, 8000, 120, nullptr, 0 }, { "highcut", "High Cut", kdHz, 200, 20000, 14000, nullptr, 0 },
      { "stereo", "Stereo", kdPct, 0, 100, 100, nullptr, 0 } },
    { { "type", "Type", kdChoice, 0, 15, 2, kFilterNames, 16 }, { "cutoff", "Cutoff", kdHz, 20, 20000, 9000, nullptr, 0 },
      { "reso", "Reso", kdPct, 0, 100, 35, nullptr, 0 }, { "spread", "Spread", kdSt, -24, 24, 0, nullptr, 0 },
      { "resmod", "Res Mod", kdBi, -100, 100, 0, nullptr, 0 } },
    { { "bits", "Bits", kdBits, 1, 16, 8, nullptr, 0 }, { "rate", "Rate", kdHz, 200, 48000, 6000, nullptr, 0 },
      { "crunch", "Crunch", kdPct, 0, 100, 0, nullptr, 0 }, { "aim", "Aim", kdChoice, 0, 3, 0, kAimNames, 4 },
      { "soft", "Soft", kdPct, 0, 100, 40, nullptr, 0 } },
    { { "trim", "Trim", kdDb, -24, 12, 0, nullptr, 0 }, { "squeeze", "Squeeze", kdPct, 0, 100, 0, nullptr, 0 },
      { "punch", "Punch", kdBi, -100, 100, 0, nullptr, 0 }, { "body", "Body", kdBi, -100, 100, 0, nullptr, 0 },
      { "stereo", "Stereo", kdPct, 0, 100, 0, nullptr, 0 } },
    { { "center", "Center", kdBi, -100, 100, 0, nullptr, 0 }, { "haas", "Haas", kdPct, 0, 100, 0, nullptr, 0 },
      { "haastime", "Haas Time", kdMs, 0.5f, 40, 12, nullptr, 0 }, { "law", "Law", kdChoice, 0, 1, 0, kLawNames, 2 },
      { "trim", "Trim", kdDb, -12, 6, 0, nullptr, 0 } },
    { { "width", "Width", kdPct, 0, 200, 150, nullptr, 0 }, { "monobelow", "Mono Below", kdHzOff, 20, 500, 120, nullptr, 0 },
      { "space", "Space", kdPct, 0, 100, 50, nullptr, 0 }, { "trim", "Trim", kdDb, -12, 6, 0, nullptr, 0 },
      { "air", "Air", kdBi, -100, 100, 0, nullptr, 0 } } };

constexpr Def kBentDef[kNumSound - kBent0] = {
    { "b_loop", "Loop", kdPct, 0, 100, 0, nullptr, 0 }, { "b_drift", "Drift", kdPct, 0, 100, 0, nullptr, 0 },
    { "b_skip", "Skip", kdPct, 0, 100, 0, nullptr, 0 }, { "b_step", "Step", kdPct, 0, 100, 0, nullptr, 0 },
    { "b_cross", "Cross", kdPct, 0, 100, 0, nullptr, 0 }, { "b_leak", "Leak", kdPct, 0, 100, 0, nullptr, 0 },
    { "b_patch", "Patch", kdChoice, 0, 2, 0, kPatchNames, 3 }, { "b_bend", "Bend", kdSwitch, 0, 1, 0, nullptr, 0 } };

constexpr Def defOf(int i)                             // for everything up to kSlot0 and the BENT page
{
    if (i < kNumGlobal) return kGlobalDef[i];
    if (i >= kBent0) return kBentDef[i - kBent0];
    const int s = (i - kNumGlobal) / kNumFields, f = (i - kNumGlobal) % kNumFields;
    return f >= fA ? kOwnDef[s][f - fA] : kCommonDef[f];
}

}  // namespace cvz
