// cvz_programs.h - Curvez: start values and factory programs (shared with the tests).
// SPDX-License-Identifier: MIT
#pragma once

#include <memory>
#include <vector>

#include "cvz_curves.h"

namespace cvz {

constexpr int kBarFrames = 45;                          // frames of one curve column on the screen: BAR_F in tools/make_skin.py
// A value that lands on frame k of n whether the host rounds v * (n - 1) or takes the floor of v * n.
inline float frameValue(float y, int n) { const int k = std::clamp((int)(y * (float)(n - 1) + 0.5f), 0, n - 1); return ((float)k + 0.5f) / (float)n; }

// The 64 columns of a shaper's picture.
inline void columnsOf(const Curve& c, const Table& t, int shaper, float* out)
{
    for (int i = 0; i < kPoints; ++i)
    {
        const double x = (i + 0.5) / kPoints;
        out[i] = frameValue(shaper == kTime ? (float)c.eval(x) : t.at(x), kBarFrames);
    }
}

struct KV { int p; float v; };
struct Prog { const char* name; std::vector<KV> kv; };

// Where each shaper starts when its Mix is first turned up.
inline const std::vector<KV>& startValues()
{
    static const std::vector<KV> k = {
        { P(kTime, fCurve), tHalf }, { P(kTime, fLength), L1B }, { P(kTime, fSmooth), 25 },
        { P(kDrive, fCurve), sPluck4 }, { P(kDrive, fLength), L1B }, { P(kDrive, fDepth), 60 },
        { P(kNoise, fCurve), sFlat }, { P(kNoise, fLength), L1B }, { P(kNoise, fEnv), 100 }, { P(kNoise, fAttack), 4 }, { P(kNoise, fRelease), 220 },
        { P(kFilter, fCurve), sSine }, { P(kFilter, fLength), L2 }, { P(kFilter, fDepth), 60 },
        { P(kCrush, fCurve), sRand8 }, { P(kCrush, fLength), L1B }, { P(kCrush, fDepth), 100 },
        { P(kVolume, fCurve), sDuck }, { P(kVolume, fLength), L4 }, { P(kVolume, fDepth), 68 }, { P(kVolume, fA), 2 }, { P(kVolume, fMix), 100 },
        { P(kPan, fCurve), sSine }, { P(kPan, fLength), L1B },
        { P(kWidth, fCurve), sFlat }, { P(kWidth, fLength), L1B } };
    return k;
}

inline void defaults(float* v)                          // plain values, kNumParams of them
{
    for (int i = 0; i < kNumParams; ++i) v[i] = 0.0f;
    for (int i = 0; i < kSlot0; ++i) v[i] = defOf(i).def;
    for (int i = kBent0; i < kNumSound; ++i) v[i] = defOf(i).def;
    for (int s = 0; s < kNumShapers; ++s)
    {
        v[kSlot0 + s] = (float)s;
        v[kPenX0 + 2 * s] = v[kPenX0 + 2 * s + 1] = 0.5f;
        v[kPhase0 + 2 * s + 1] = 1.0f;
    }
    for (const KV& k : startValues()) v[k.p] = k.v;
}

enum { ndWhite, ndPink, ndBrown, ndVinyl, ndTape, ndCassette, ndRain, ndWind, ndHum, ndStatic, ndMachine, ndBreath };
enum { flLow12, flLow24, flLadder, flAcid, flHigh12, flHigh24, flDirt, flBand12, flBand24, flNotch, flPeak, flPh4, flPh8, flJet, flComb, flVowel };
enum { drTube, drClip, drVelvet, drRazor, drOctave, drRect, drSkew, drSine, drTri, drShatter };
enum { bdFull, bdLow, bdMid, bdHigh, bdLowMid, bdMidHigh };
enum { rnLoop, rnHit, rnHitLoop };

inline const std::vector<Prog>& programs()
{
    constexpr int T = P(kTime, 0), DR = P(kDrive, 0), N = P(kNoise, 0), F = P(kFilter, 0), CR = P(kCrush, 0), V = P(kVolume, 0), PN = P(kPan, 0), W = P(kWidth, 0);
    static const std::vector<Prog> p = {
        { "Fresh Curvez", {} },
        // --- time
        { "Half Speed", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fB, 20 } } },
        { "Dusty Half", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fB, 45 }, { T + fC, -30 }, { N + fMix, 100 }, { N + fA, ndVinyl }, { N + fB, 55 },
            { N + fEnv, 0 }, { F + fMix, 100 }, { F + fA, flLow12 }, { F + fB, 7000 }, { F + fC, 15 }, { F + fDepth, 12 }, { F + fLength, L2B } } },
        { "Tape Stop", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tLateStop } } },
        { "End Roll", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tEndRoll }, { T + fLength, L2B }, { F + fMix, 100 }, { F + fA, flHigh12 },
            { F + fCurve, sBuild }, { F + fB, 1200 }, { F + fC, 30 }, { F + fDepth, 85 }, { F + fLength, L2B } } },
        { "Turnback", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tTurn }, { T + fLength, L2B } } },
        { "Back Beat", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tBackBeat }, { T + fLength, L2 }, { T + fD, 20 } } },
        { "Reshuffled", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tShuf16 }, { T + fSmooth, 12 } } },
        { "Scratch Hand", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tScratch }, { T + fDepth, 70 } } },
        { "Ghost Repeat", { { V + fMix, 0 }, { T + fMix, 45 }, { T + fCurve, tRep2 }, { T + fLength, L2 }, { T + fE, 60 }, { T + fC, 35 }, { T + fD, 30 }, { T + fSmooth, 45 } } },
        // --- volume
        { "Soft Breath", { { V + fCurve, sDuckSoft }, { V + fDepth, 70 }, { V + fSmooth, 30 }, { V + fA, 3 } } },
        { "Duck The Lows", { { V + fBand, bdLow }, { V + fDepth, 100 } } },
        { "Soft Landing", { { V + fRun, rnHit }, { V + fCurve, sDuckSoft }, { V + fLength, L4 }, { V + fDepth, 80 }, { V + fA, 4 } } },
        { "Trance Gate", { { V + fCurve, sTranceA }, { V + fLength, L1B }, { V + fDepth, 100 }, { V + fSmooth, 6 }, { V + fA, 2 } } },
        { "Ping Gate", { { V + fCurve, sGate8 }, { V + fLength, L1B }, { V + fDepth, 90 }, { V + fE, 12.5f }, { V + fSmooth, 14 }, { V + fA, 2 } } },
        { "Punch Press", { { V + fCurve, sFlat }, { V + fB, 60 }, { V + fC, 45 }, { V + fD, 15 }, { V + fA, -3 } } },
        { "Offbeat Pump", { { V + fCurve, sPump }, { V + fDepth, 68 }, { V + fA, 5.5f }, { W + fMix, 100 }, { W + fCurve, sPump }, { W + fLength, L4 }, { W + fA, 160 } } },
        // --- filter
        { "Acid Sweep", { { V + fMix, 0 }, { F + fMix, 100 }, { F + fA, flAcid }, { F + fB, 5200 }, { F + fC, 70 }, { F + fCurve, sPluck8 }, { F + fLength, L1B },
            { F + fDepth, 62 }, { F + fE, 15 } } },
        { "Wob Bass", { { V + fCurve, sFlat }, { V + fA, 2 }, { F + fMix, 100 }, { F + fA, flLadder }, { F + fB, 3400 }, { F + fC, 45 }, { F + fCurve, sWobShift }, { F + fLength, L2B },
            { F + fDepth, 75 }, { DR + fMix, 70 }, { DR + fB, 14 }, { DR + fDepth, 0 } } },
        { "Talking", { { V + fMix, 0 }, { F + fMix, 85 }, { F + fA, flVowel }, { F + fB, 2400 }, { F + fC, 55 }, { F + fCurve, sZigzag }, { F + fLength, L1B },
            { F + fDepth, 60 }, { F + fSmooth, 25 } } },
        { "Jet Stream", { { V + fMix, 0 }, { F + fMix, 70 }, { F + fA, flJet }, { F + fB, 6500 }, { F + fC, 60 }, { F + fLength, L4B }, { F + fDepth, 70 }, { F + fD, 5 } } },
        { "Slow Phase", { { V + fMix, 0 }, { F + fMix, 90 }, { F + fA, flPh8 }, { F + fB, 3200 }, { F + fC, 45 }, { F + fLength, L2B }, { F + fDepth, 55 }, { F + fD, 7 } } },
        { "Finger Wah", { { V + fCurve, sFlat }, { V + fA, 5 }, { F + fMix, 100 }, { F + fA, flBand12 }, { F + fB, 2600 }, { F + fC, 62 }, { F + fCurve, sFlat }, { F + fEnv, 60 },
            { F + fAttack, 12 }, { F + fRelease, 180 } } },
        { "Tuned Strings", { { V + fMix, 0 }, { F + fMix, 55 }, { F + fA, flComb }, { F + fB, 440 }, { F + fC, 70 }, { F + fCurve, sRand8 }, { F + fDepth, 28 }, { F + fSmooth, 5 } } },
        // --- drive and crush
        { "Warm Pulse", { { V + fMix, 0 }, { DR + fMix, 80 }, { DR + fB, 20 }, { DR + fE, -20 } } },
        { "Velvet Lows", { { V + fMix, 0 }, { DR + fMix, 60 }, { DR + fA, drVelvet }, { DR + fBand, bdLowMid }, { DR + fCurve, sFlat } } },
        { "Fold And Unfold", { { V + fMix, 0 }, { DR + fMix, 75 }, { DR + fA, drSine }, { DR + fB, 24 }, { DR + fD, 20 }, { DR + fCurve, sSine }, { DR + fDepth, 90 }, { DR + fE, -25 } } },
        { "Crumbling Steps", { { V + fMix, 0 }, { CR + fMix, 85 }, { CR + fA, 6 }, { CR + fB, 3500 }, { CR + fCurve, sStairsDn } } },
        { "Sizzle Hats", { { V + fMix, 0 }, { CR + fMix, 70 }, { CR + fBand, bdHigh }, { CR + fA, 5 }, { CR + fB, 5200 }, { CR + fCurve, sPluck8 }, { CR + fE, 70 } } },
        // --- noise, pan, width
        { "Sand On The Beat", { { V + fMix, 0 }, { N + fMix, 100 }, { N + fA, ndCassette }, { N + fB, 62 }, { N + fC, 500 }, { N + fRelease, 120 } } },
        { "Rain Room", { { V + fMix, 0 }, { N + fMix, 100 }, { N + fA, ndRain }, { N + fB, 48 }, { N + fEnv, -60 }, { N + fRelease, 500 }, { W + fMix, 80 }, { W + fC, 40 } } },
        { "Slow Orbit", { { V + fMix, 0 }, { PN + fMix, 100 }, { PN + fLength, L2B }, { PN + fDepth, 75 }, { PN + fB, 40 }, { PN + fC, 9 } } },
        { "Wide Open", { { V + fMix, 0 }, { W + fMix, 100 }, { W + fC, 70 }, { W + fE, 20 } } },
        // --- several at once
        { "Worn Cassette", { { T + fMix, 100 }, { T + fCurve, tStraight }, { T + fB, 60 }, { DR + fMix, 60 }, { DR + fB, 12 }, { DR + fDepth, 0 },
            { N + fMix, 100 }, { N + fA, ndCassette }, { N + fB, 42 }, { N + fEnv, 40 }, { F + fMix, 100 }, { F + fA, flLow12 }, { F + fB, 8500 }, { F + fC, 10 },
            { F + fDepth, 8 }, { F + fLength, L4B }, { V + fCurve, sFlat }, { V + fB, 35 } } },
        { "Eight Bar Build", { { V + fCurve, sGate16 }, { V + fLength, L1B }, { V + fDepth, 60 }, { F + fMix, 100 }, { F + fA, flHigh12 }, { F + fB, 1800 }, { F + fCurve, sRise },
            { F + fLength, L8B }, { F + fDepth, 90 }, { N + fMix, 100 }, { N + fA, ndWhite }, { N + fB, 60 }, { N + fCurve, sSwell }, { N + fLength, L8B }, { N + fEnv, 0 },
            { W + fMix, 100 }, { W + fCurve, sRise }, { W + fLength, L8B } } },
        { "Bell Tremor", { { V + fMix, 45 }, { V + fCurve, sSine }, { V + fLength, L110 }, { V + fDepth, 100 }, { V + fSmooth, 0 }, { V + fA, 3 }, { PN + fMix, 100 }, { PN + fDepth, 35 } } },
        { "Busted Sampler", { { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tRep8 }, { T + fBand, bdMidHigh }, { T + fDepth, 50 }, { CR + fMix, 80 }, { CR + fA, 9 },
            { CR + fB, 9000 }, { CR + fCurve, sFlat } } },
        // --- BENT
        { "Bent: Loose Wires", { { kBend, 1 }, { kDrift, 55 }, { kCross, 60 }, { V + fDepth, 45 }, { V + fA, 4.5f }, { F + fMix, 90 }, { F + fC, 55 }, { PN + fMix, 80 } } },
        { "Bent: Own Tail", { { kBend, 1 }, { kLoop, 46 }, { V + fDepth, 30 }, { V + fA, 0.5f }, { F + fMix, 100 }, { F + fA, flBand12 }, { F + fB, 5000 }, { F + fC, 40 }, { F + fLength, L1B } } },
        { "Bent: Frozen Steps", { { kBend, 1 }, { kStep, 78 }, { kSkip, 45 }, { V + fMix, 0 }, { T + fMix, 100 }, { T + fCurve, tWander } } },
        { "Bent: Leaky Motor", { { kBend, 1 }, { kLeak, 55 }, { kPatch, 1 }, { V + fMix, 70 }, { F + fMix, 100 }, { F + fC, 55 }, { F + fB, 6000 } } },
    };
    return p;
}

inline void valuesOf(const Prog& pr, float* v)          // with the curve pictures that belong to it
{
    defaults(v);
    for (const KV& k : pr.kv) v[k.p] = k.v;
    auto c = std::make_unique<Curve>();
    auto t = std::make_unique<Table>();
    for (int s = 0; s < kNumShapers; ++s)
    {
        buildCurve(*c, s, std::max(1, (int)v[P(s, fCurve)]), nullptr);
        t->build(*c, s == kTime ? 0.0f : v[P(s, fSmooth)] * 0.01f, (int)v[P(s, fRun)] == 1);
        columnsOf(*c, *t, s, v + kCol0 + s * kPoints);
    }
}

}  // namespace cvz
