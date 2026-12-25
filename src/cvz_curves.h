// cvz_curves.h - Curvez: the curves. One cycle, x 0..1, y 0..1 (1 = top), made of up to kMaxSegs pieces with exact hard
// edges between them. TIME reads the pieces directly in double precision (its y is a tape position, so a rounded curve
// would be out of tune); the other shapers read a 2048-point table, optionally smoothed round the loop.
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "cvz_params.h"

namespace cvz {

struct Seg { double x0, inv, y0, dy; float bend; int kind; };      // kind 0: line / parabola (bend), 1: S, 2: exponential

struct Curve
{
    static constexpr int kMaxSegs = 200;
    Seg s[kMaxSegs];
    int n = 0;

    void clear() { n = 0; }
    void add(double x0, double x1, double y0, double y1, int kind = 0, float bend = 0.0f)
    {
        if (n >= kMaxSegs || x1 - x0 < 1e-9) return;
        s[n++] = { x0, 1.0 / (x1 - x0), y0, y1 - y0, bend, kind };
    }
    static double at(const Seg& g, double x)
    {
        double t = (x - g.x0) * g.inv;
        t = t < 1.0 ? (t > 0.0 ? t : 0.0) : 1.0;
        if (g.kind == 0) t += (double)g.bend * (t * t - t);
        else if (g.kind == 1) t = t * t * (3.0 - 2.0 * t);
        else t = (1.0 - std::exp(-(double)g.bend * t)) / (1.0 - std::exp(-(double)g.bend));
        return g.y0 + g.dy * t;
    }
    int find(double x, int hint) const                              // hint: where the last one was
    {
        if (n <= 1) return 0;
        if (hint >= 0 && hint < n && x >= s[hint].x0)
        {
            if (hint + 1 >= n || x < s[hint + 1].x0) return hint;
            if (hint + 2 >= n || x < s[hint + 2].x0) return hint + 1;
        }
        int lo = 0, hi = n - 1;
        while (lo < hi)
        {
            const int mid = (lo + hi + 1) >> 1;
            if (s[mid].x0 <= x) lo = mid; else hi = mid - 1;
        }
        return lo;
    }
    double eval(double x) const { return n ? at(s[find(x, 0)], x) : 1.0; }
};

// ---- shapes for DRIVE .. WIDTH. Top = the knob's full value, so a curve that rests at the top leaves the sound alone.
constexpr const char* kShapeNames[] = {
    "Drawn", "Flat", "Duck", "Duck Soft", "Duck Long", "Duck Late", "Pump", "Sine", "Triangle", "Fall", "Rise", "Square",
    "Gate 8", "Gate 16", "Trance A", "Trance B", "Trance C", "Tresillo", "Offbeat", "Pluck 4", "Pluck 8", "Swell",
    "Swell 4", "Stairs Dn", "Stairs Up", "Zigzag", "Random 8", "Random 16", "Bounce", "Heartbeat", "Wob Shift", "Wob Trip",
    "Drop", "Build", "Hook" };
constexpr int kNumShapes = (int)(sizeof(kShapeNames) / sizeof(kShapeNames[0]));
enum Sh { sDrawn, sFlat, sDuck, sDuckSoft, sDuckLong, sDuckLate, sPump, sSine, sTri, sFall, sRise, sSquare, sGate8, sGate16,
          sTranceA, sTranceB, sTranceC, sTresillo, sOffbeat, sPluck4, sPluck8, sSwell, sSwell4, sStairsDn, sStairsUp, sZigzag,
          sRand8, sRand16, sBounce, sHeart, sWobShift, sWobTrip, sDrop, sBuild, sHook };

// ---- curves for TIME. Top = now, bottom = one whole cycle ago.
constexpr const char* kTimeNames[] = {
    "Drawn", "Straight", "Half Speed", "Half x2", "Half x4", "Tape Stop", "Late Stop", "Spin Up", "Repeat 2", "Repeat 4",
    "Repeat 8", "Repeat 16", "Roll Up", "End Roll", "Turnback", "Back Beat", "Backward", "Back x4", "Scratch", "Scribble",
    "Rewind", "Double", "Shuffle 8", "Shuffle16", "Sine", "Wander", "Stop x2" };
constexpr int kNumTimes = (int)(sizeof(kTimeNames) / sizeof(kTimeNames[0]));
enum Tm { tDrawn, tStraight, tHalf, tHalf2, tHalf4, tStop, tLateStop, tSpinUp, tRep2, tRep4, tRep8, tRep16, tRollUp, tEndRoll,
          tTurn, tBackBeat, tBackward, tBack4, tScratch, tScribble, tRewind, tDouble, tShuf8, tShuf16, tSine, tWander, tStop2 };

inline void gates(Curve& c, const char* p, double lowY = 0.0)       // 'x' open, '-' shut, '=' held from the one before
{
    int n = 0; while (p[n]) ++n;
    for (int i = 0; i < n; )
    {
        int j = i + 1;
        if (p[i] == 'x') while (j < n && p[j] == '=') ++j; else while (j < n && p[j] == '-') ++j;
        const double a = (double)i / n, b = (double)j / n;
        if (p[i] == 'x') { const double e = b - 0.18 / n; c.add(a, e, 1, 1); c.add(e, b, lowY, lowY); }
        else c.add(a, b, lowY, lowY);
        i = j;
    }
}
inline void sines(Curve& c, double a, double b, int cycles, double hi = 1.0, double lo = 0.0)   // starts at the top
{
    const double w = (b - a) / cycles;
    for (int i = 0; i < cycles; ++i) { c.add(a + i * w, a + (i + 0.5) * w, hi, lo, 1); c.add(a + (i + 0.5) * w, a + (i + 1) * w, lo, hi, 1); }
}

inline void buildShape(Curve& c, int shape)
{
    c.clear();
    switch (shape)
    {
        case sDuck: c.add(0, 0.03, 0, 0); c.add(0.03, 0.62, 0, 1, 2, 3.2f); c.add(0.62, 1, 1, 1); break;
        case sDuckSoft: c.add(0, 0.05, 0.28, 0.22, 1); c.add(0.05, 0.70, 0.22, 1, 1); c.add(0.70, 1, 1, 1); break;
        case sDuckLong: c.add(0, 0.10, 0, 0); c.add(0.10, 0.96, 0, 1, 1); c.add(0.96, 1, 1, 1); break;
        case sDuckLate: c.add(0, 0.25, 0, 0); c.add(0.25, 0.50, 0, 1, 2, 2.5f); c.add(0.50, 1, 1, 1); break;
        case sPump: c.add(0, 0.5, 0, 0.85, 0, 0.75f); c.add(0.5, 0.94, 0.85, 1, 0, -1); c.add(0.94, 1, 1, 0, 1); break;
        case sSine: sines(c, 0, 1, 1); break;
        case sTri: c.add(0, 0.5, 1, 0); c.add(0.5, 1, 0, 1); break;
        case sFall: c.add(0, 1, 1, 0); break;
        case sRise: c.add(0, 1, 0, 1); break;
        case sSquare: c.add(0, 0.5, 1, 1); c.add(0.5, 1, 0, 0); break;
        case sGate8: for (int i = 0; i < 8; ++i) { c.add(i / 8.0, (i + 0.5) / 8, 1, 1); c.add((i + 0.5) / 8, (i + 1) / 8.0, 0, 0); } break;
        case sGate16: for (int i = 0; i < 16; ++i) { c.add(i / 16.0, (i + 0.6) / 16, 1, 1); c.add((i + 0.6) / 16, (i + 1) / 16.0, 0, 0); } break;
        case sTranceA: gates(c, "x-x-xx-xx-x-xx-x"); break;
        case sTranceB: gates(c, "x==-x-x==-x-x-xx"); break;
        case sTranceC: gates(c, "xx-xx-x-xxxx-x-x"); break;
        case sTresillo: gates(c, "x=-x=-x=x=-x=-x="); break;
        case sOffbeat: for (int i = 0; i < 4; ++i) { c.add(i / 4.0, (i + 0.5) / 4, 0, 0); c.add((i + 0.5) / 4, (i + 0.95) / 4, 1, 1); c.add((i + 0.95) / 4, (i + 1) / 4.0, 0, 0); } break;
        case sPluck4: for (int i = 0; i < 4; ++i) c.add(i / 4.0, (i + 1) / 4.0, 1, 0, 2, 4.0f); break;
        case sPluck8: for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, i % 2 ? 0.72 : 1, 0, 2, 3.4f); break;
        case sSwell: c.add(0, 0.94, 0, 1, 0, 0.85f); c.add(0.94, 1, 1, 0, 1); break;
        case sSwell4: for (int i = 0; i < 4; ++i) { c.add(i / 4.0, (i + 0.9) / 4, 0, 1, 0, 0.7f); c.add((i + 0.9) / 4, (i + 1) / 4.0, 1, 0, 1); } break;
        case sStairsDn: for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, 1 - i / 7.0, 1 - i / 7.0); break;
        case sStairsUp: for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, i / 7.0, i / 7.0); break;
        case sZigzag: for (int i = 0; i < 4; ++i) { const double h = 1 - i * 0.22; c.add(i / 4.0, (i + 0.5) / 4, h, 0); c.add((i + 0.5) / 4, (i + 1) / 4.0, 0, 1 - ((i + 1) % 4) * 0.22); } break;
        case sRand8: { const double v[8] = { 1, 0.35, 0.7, 0.1, 0.85, 0.5, 0, 0.6 }; for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, v[i], v[i]); break; }
        case sRand16: { const double v[16] = { 1, 0.2, 0.55, 0.8, 0.1, 0.65, 0.35, 0.95, 0.45, 0, 0.75, 0.3, 0.9, 0.15, 0.6, 0.4 };
                        for (int i = 0; i < 16; ++i) c.add(i / 16.0, (i + 1) / 16.0, v[i], v[i]);
                        break; }
        case sBounce: { const double e[6] = { 0, 0.40, 0.66, 0.83, 0.94, 1 }; const double h[5] = { 1, 0.72, 0.5, 0.32, 0.18 };
                        for (int i = 0; i < 5; ++i) c.add(e[i], e[i + 1], h[i], 0, 0, 0.9f);
                        break; }
        case sHeart: c.add(0, 0.16, 1, 0, 2, 3); c.add(0.16, 0.25, 0, 0); c.add(0.25, 0.50, 0.75, 0, 2, 3); c.add(0.50, 1, 0, 0); break;
        case sWobShift: sines(c, 0, 0.25, 1); sines(c, 0.25, 0.5, 2); sines(c, 0.5, 0.75, 3); sines(c, 0.75, 1, 4); break;
        case sWobTrip: sines(c, 0, 0.5, 3); sines(c, 0.5, 1, 2); break;
        case sDrop: c.add(0, 0.75, 1, 1); c.add(0.75, 1, 1, 0, 0, 0.8f); break;
        case sBuild: for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, i / 8.0, (i + 1) / 8.0 + (i < 7 ? 0.10 : 0.0), 0, 0.5f); break;
        case sHook: { const double v[8] = { 0, 0.9, 0.9, 0.3, 1, 0, 0.6, 1 }; for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, v[i], v[i] * 0.65, 2, 2.0f); break; }
        default: c.add(0, 1, 1, 1); break;
    }
}

// o = how far back, in cycles. A slope of 1/2 is half speed, 1 stands still, 2 runs backwards at normal speed.
inline void back(Curve& c, double x0, double x1, double o0, double slope) { c.add(x0, x1, 1 - o0, 1 - (o0 + slope * (x1 - x0))); }

inline void buildTime(Curve& c, int t)
{
    c.clear();
    auto repeats = [&](int n) { for (int i = 0; i < n; ++i) c.add((double)i / n, (i + 1.0) / n, 1 - (double)i / n, 1 - (double)i / n); };
    auto shuffle = [&](const int* src, int n) { for (int i = 0; i < n; ++i) { const double y = 1 - (double)(i - src[i]) / n; c.add((double)i / n, (i + 1.0) / n, y, y); } };
    auto stop = [&](double a, double b) { c.add(a, b, 1, 1 - (b - a) * 0.5, 0, 1.0f); };       // speed 1 -> 0
    switch (t)
    {
        case tHalf: back(c, 0, 1, 0, 0.5); break;
        case tHalf2: back(c, 0, 0.5, 0, 0.5); back(c, 0.5, 1, 0, 0.5); break;
        case tHalf4: for (int i = 0; i < 4; ++i) back(c, i / 4.0, (i + 1) / 4.0, 0, 0.5); break;
        case tStop: stop(0, 1); break;
        case tLateStop: c.add(0, 0.5, 1, 1); stop(0.5, 1); break;
        case tStop2: stop(0, 0.5); stop(0.5, 1); break;
        case tSpinUp: c.add(0, 0.5, 1, 0.75, 0, -1.0f); c.add(0.5, 1, 1, 1); break;
        case tRep2: repeats(2); break;
        case tRep4: repeats(4); break;
        case tRep8: repeats(8); break;
        case tRep16: repeats(16); break;
        case tRollUp: c.add(0, 0.5, 1, 1);
            for (int i = 0; i < 2; ++i) c.add(0.5 + i / 8.0, 0.5 + (i + 1) / 8.0, 1 - i / 8.0, 1 - i / 8.0);
            for (int i = 0; i < 4; ++i) c.add(0.75 + i / 16.0, 0.75 + (i + 1) / 16.0, 0.75 - i / 16.0, 0.75 - i / 16.0);
            break;
        case tEndRoll: c.add(0, 0.75, 1, 1); for (int i = 0; i < 4; ++i) c.add(0.75 + i / 16.0, 0.75 + (i + 1) / 16.0, 1 - i / 16.0, 1 - i / 16.0); break;
        case tTurn: c.add(0, 0.5, 1, 1); back(c, 0.5, 1, 0, 2); break;
        case tBackBeat: for (int i = 0; i < 2; ++i) { c.add(i / 2.0, i / 2.0 + 0.25, 1, 1); back(c, i / 2.0 + 0.25, i / 2.0 + 0.5, 0, 2); } break;
        case tBackward: back(c, 0, 0.5, 0, 2); back(c, 0.5, 1, 0, 2); break;
        case tBack4: for (int i = 0; i < 4; ++i) back(c, i / 4.0, (i + 1) / 4.0, 0, 2); break;
        case tScratch: for (int i = 0; i < 4; ++i) { c.add(i / 4.0, (i + 0.5) / 4, 1, 0.80, 1); c.add((i + 0.5) / 4, (i + 1) / 4.0, 0.80, 1, 1); } break;
        case tScribble: c.add(0, 0.5, 1, 1);
            for (int i = 0; i < 8; ++i) { c.add(0.5 + i / 16.0, 0.5 + (i + 0.5) / 16, 1, 0.95, 1); c.add(0.5 + (i + 0.5) / 16, 0.5 + (i + 1) / 16.0, 0.95, 1, 1); } break;
        case tRewind: c.add(0, 0.75, 1, 1); back(c, 0.75, 1, 0, 3.5); break;
        case tDouble: back(c, 0, 0.5, 0.5, -1); back(c, 0.5, 1, 0.5, -1); break;
        case tShuf8: { const int s[8] = { 0, 1, 0, 3, 2, 2, 6, 5 }; shuffle(s, 8); break; }
        case tShuf16: { const int s[16] = { 0, 1, 2, 2, 4, 5, 4, 3, 8, 8, 8, 11, 12, 10, 14, 14 }; shuffle(s, 16); break; }
        case tSine: sines(c, 0, 1, 1); break;
        case tWander: { const double v[9] = { 1, 0.45, 0.8, 0.15, 0.6, 0.3, 0.9, 0.5, 1 }; for (int i = 0; i < 8; ++i) c.add(i / 8.0, (i + 1) / 8.0, v[i], v[i + 1], 1); break; }
        default: c.add(0, 1, 1, 1); break;
    }
}

// 64 drawn points -> pieces: a line from the middle of one point to the middle of the next; where two neighbours are
// further apart than `jump`, a hard edge between them, with each side's own slope carried up to it.
inline void buildDrawn(Curve& c, const float* v, double jump)
{
    c.clear();
    const int N = kPoints;
    auto hard = [&](int i) { return std::fabs((double)v[(i + 1) % N] - v[i]) > jump || i == N - 1; };
    for (int i = 0; i < N; ++i)
    {
        const double x0 = (double)i / N, h = 0.5 / N, y = v[i];
        const bool hl = hard((i + N - 1) % N), hr = hard(i);
        const double before = hl ? y : 0.5 * (y + v[(i + N - 1) % N]), after = hr ? y : 0.5 * (y + v[(i + 1) % N]);
        const double lo = hl ? (hr ? y : std::clamp(y - (after - y), 0.0, 1.0)) : before;
        const double hi = hr ? (hl ? y : std::clamp(y + (y - before), 0.0, 1.0)) : after;
        if (std::fabs((y - lo) - (hi - y)) < 1e-7) c.add(x0, x0 + 2 * h, lo, hi);
        else { c.add(x0, x0 + h, lo, y); c.add(x0 + h, x0 + 2 * h, y, hi); }
    }
}
constexpr double kJumpShape = 0.20, kJumpTime = 0.045;

inline void buildCurve(Curve& c, int shaper, int index, const float* drawn)
{
    if (index == 0) buildDrawn(c, drawn, shaper == kTime ? kJumpTime : kJumpShape);
    else if (shaper == kTime) buildTime(c, index);
    else buildShape(c, index);
}

struct Table
{
    static constexpr int N = 2048;
    float t[N + 1];

    // smooth 0..1: how much of the loop the corners are spread over; once = a curve that plays once (its ends do not blend)
    void build(const Curve& c, float smooth, bool once = false)
    {
        int k = 0;
        for (int i = 0; i < N; ++i) { const double x = (i + 0.5) / N; k = c.find(x, k); t[i] = (float)Curve::at(c.s[k], x); }
        const int r = (int)(smooth * smooth * 0.16f * N);
        if (r > 0) for (int pass = 0; pass < 3; ++pass)                // three box averages round the loop: a soft bell
        {
            auto in = [&](int i) { return once ? std::clamp(i, 0, N - 1) : (i + N) % N; };
            double sum = 0;
            for (int i = -r; i <= r; ++i) sum += t[in(i)];
            const double g = 1.0 / (2 * r + 1);
            for (int i = 0; i < N; ++i)
            {
                tmp_[i] = (float)(sum * g);
                sum += t[in(i + r + 1)] - t[in(i - r)];
            }
            std::copy(tmp_, tmp_ + N, t);
        }
        t[N] = once ? t[N - 1] : t[0];
    }
    float at(double phase) const                      // phase 0..1; a hard edge stays hard
    {
        const float p = (float)phase * N - 0.5f;
        const int i = p < 0 ? 0 : std::min((int)p, N - 1);
        const float f = p < 0 ? 0.0f : p - (float)i, a = t[i], b = t[i + 1], d = b - a;
        if (d > 0.15f || d < -0.15f) return f < 0.5f ? a : b;
        return a + f * d;
    }
private:
    float tmp_[N];
};

}  // namespace cvz
