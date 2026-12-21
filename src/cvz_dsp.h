// cvz_dsp.h - Curvez: the eight effects. Each one works on a short stretch (at most kChunk frames) of two channels and
// gets e[] = where its curve stands, 0..1, for every frame (1 = the knobs' full value). No allocation after construction.
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "cvz_curves.h"

namespace cvz {

constexpr int kChunk = 32;
constexpr float kPi = 3.14159265f;

inline float clampf(float x, float lo, float hi) { return x > lo ? (x < hi ? x : hi) : lo; }      // NaN gives lo
inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }
inline float fastExp2(float x)
{
    x = clampf(x, -60.0f, 60.0f);
    const int i = (int)(x + 64.0f) - 64;
    const float f = x - (float)i;
    union { uint32_t i; float f; } u;
    u.i = (uint32_t)(i + 127) << 23;
    return u.f * (1.0f + f * (0.6951786f + f * (0.2276434f + f * 0.0771780f)));
}
inline float fastLog2(float x)
{
    union { float f; uint32_t i; } u = { x };
    const float e = (float)((int)(u.i >> 23) - 128);
    u.i = (u.i & 0x7fffffu) | 0x3f800000u;
    return e + ((-0.33582878f * u.f + 2.0f) * u.f - 0.65871759f);
}
inline float sat(float x)                              // tanh, close enough to hear no difference
{
    x = clampf(x, -3.0f, 3.0f);
    const float q = x * x;
    return x * (27.0f + q) / (27.0f + 9.0f * q);
}
inline float sinp(float x)                             // sin(pi * x), any x, within 0.1 %
{
    x -= 2.0f * std::floor(x * 0.5f + 0.5f);
    const float y = 4.0f * x * (1.0f - std::fabs(x));
    return y * (0.775f + 0.225f * std::fabs(y));
}
inline float tanFast(float x) { const float q = x * x; return x * (1.0f + q * (0.3333333f + q * (0.1333333f + q * (0.0539683f + q * 0.0218695f)))); }
inline float gOf(float hz, float fs) { const float x = kPi * clampf(hz / fs, 0.0002f, 0.47f); return x < 0.6f ? tanFast(x) : std::tan(x); }

struct Rng
{
    uint32_t s = 0x9E3779B9u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float bi() { return (float)(int32_t)next() * (1.0f / 2147483648.0f); }
    float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }
};

struct OnePole                                         // 6 dB low-pass; high-pass is x minus it
{
    float z[2] = {};
    float lp(int c, float x, float k) { z[c] += k * (x - z[c]); return z[c]; }
    void clear() { z[0] = z[1] = 0.0f; }
};
inline float poleK(float hz, float fs) { return 1.0f - std::exp(-2.0f * kPi * std::min(hz, fs * 0.45f) / fs); }

struct Svf                                             // trapezoidal state variable filter (Simper)
{
    float a[2] = {}, b[2] = {};
    void clear() { a[0] = a[1] = b[0] = b[1] = 0.0f; }
    struct Out { float lp, bp, hp; };
    Out run(int c, float x, float g, float k)
    {
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float hp = (x - (g + k) * a[c] - b[c]) * a1;
        const float bp = g * hp + a[c], lp = g * bp + b[c];
        a[c] = g * hp + bp; b[c] = g * bp + lp;
        return { lp, bp, hp };
    }
};

// ---------------------------------------------------------------------------------------------------- band split
// Two Linkwitz-Riley 24 dB crossovers. The lows also pass the upper crossover's all-pass, so the three add up flat.
struct Split
{
    Svf l1, l2, h2, m1, m2, n2, ap;
    float g1 = 0.02f, g2 = 0.2f;
    static constexpr float K = 1.41421356f;
    void set(float low, float high, float fs) { g1 = gOf(low, fs); g2 = gOf(std::max(high, low * 1.2f), fs); }
    void clear() { l1.clear(); l2.clear(); h2.clear(); m1.clear(); m2.clear(); n2.clear(); ap.clear(); }
    void run(int c, float x, float& lo, float& mid, float& hi)
    {
        const Svf::Out a = l1.run(c, x, g1, K);
        const float l = l2.run(c, a.lp, g1, K).lp, h = h2.run(c, a.hp, g1, K).hp;
        const Svf::Out p = ap.run(c, l, g2, K);
        lo = p.lp - K * p.bp + p.hp;
        const Svf::Out b = m1.run(c, h, g2, K);
        mid = m2.run(c, b.lp, g2, K).lp;
        hi = n2.run(c, b.hp, g2, K).hp;
    }
};

// ---------------------------------------------------------------------------------------------------------- TIME
// The last ~20 seconds are kept; the curve says how far back to listen. Whenever the place jumps (a hard edge, the end
// of the loop, a knob), a new playback head takes over from the old one in a short crossfade.
struct TimeFx
{
    static constexpr int kSize = 1 << 20, kMask = kSize - 1, kHeads = 4;
    static constexpr double kMin = 2.0;                // frames: the reader needs two ahead; the dry is delayed as much
    std::vector<float> buf = std::vector<float>((size_t)kSize * 2, 0.0f);
    int w = 0;
    struct Head { double off = 0, step = 0; float g = 0; };
    Head head[2][kHeads];
    int cur[2] = { 0, 0 };
    float fadeInc = 0.005f;
    OnePole t1, t2;

    TimeFx() { clear(); }
    void clear()
    {
        for (auto& h : head) for (auto& k : h) k = Head{};
        cur[0] = cur[1] = 0;
        head[0][0].g = head[1][0].g = 1.0f; head[0][0].off = head[1][0].off = kMin;
        t1.clear(); t2.clear();
    }
    void write(float l, float r) { buf[(size_t)w * 2] = l; buf[(size_t)w * 2 + 1] = r; w = (w + 1) & kMask; }
    float read(int c, double off) const                // off frames behind the newest, 4-point cubic
    {
        const int i = (int)off;
        const float f = (float)(off - i);
        const int p = w - 1 - i;
        const float* b = buf.data() + c;
        const float y0 = b[((p + 1) & kMask) * 2], y1 = b[(p & kMask) * 2], y2 = b[((p - 1) & kMask) * 2], y3 = b[((p - 2) & kMask) * 2];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
    float play(int c, double want, double jumpThr = 6.0)
    {
        Head* h = head[c];
        want = std::clamp(want, kMin, (double)(kSize - 64));
        Head* a = &h[cur[c]];
        const double d = want - a->off;
        if (d > jumpThr || d < -jumpThr)               // faster than expected slope: that is a jump, not a movement
        {
            int q = cur[c]; float least = 9.0f;
            for (int i = 0; i < kHeads; ++i) if (i != cur[c] && h[i].g < least) { least = h[i].g; q = i; }
            cur[c] = q;
            h[q].off = want; h[q].step = 0; h[q].g = 0.0f;
        }
        else { a->step = d; a->off = want; }
        float y = 0.0f, sum = 0.0f;
        for (int i = 0; i < kHeads; ++i)
        {
            Head& k = h[i];
            if (i == cur[c]) k.g = std::min(1.0f, k.g + fadeInc);
            else
            {
                if (k.g <= 0.0f) continue;
                k.g -= fadeInc;
                if (k.g <= 0.0f) { k.g = 0.0f; continue; }
                k.off = std::clamp(k.off + k.step, kMin, (double)(kSize - 64));
            }
            const float s = k.g * k.g * (3.0f - 2.0f * k.g);
            y += s * read(c, k.off); sum += s;
        }
        return sum > 1e-6f ? y / sum : 0.0f;
    }
};

// --------------------------------------------------------------------------------------------------------- DRIVE
struct Half                                            // polyphase all-pass half-band, 2 x up or down
{
    float xa[4] = {}, ya[4] = {}, xb[4] = {}, yb[4] = {};
    void clear() { *this = Half{}; }
    static float chain(const float* k, int n, float v, float* x, float* y)
    {
        for (int i = 0; i < n; ++i) { const float o = k[i] * (v - y[i]) + x[i]; x[i] = v; y[i] = o; v = o; }
        return v;
    }
};
constexpr float kHA8[4] = { 0.07711507983f, 0.48207062506f, 0.79682047133f, 0.94125142777f };
constexpr float kHB8[4] = { 0.26596852652f, 0.66510415326f, 0.88410150855f, 0.98200541419f };
constexpr float kHA4[2] = { 0.12073211752f, 0.66320202242f }, kHB4[2] = { 0.39036218723f, 0.89078683265f };
inline void up2(Half& h, const float* A, const float* B, int n, float x, float* o)
{ o[0] = Half::chain(A, n, x, h.xa, h.ya); o[1] = Half::chain(B, n, x, h.xb, h.yb); }
inline float down2(Half& h, const float* A, const float* B, int n, const float* x)
{ return 0.5f * (Half::chain(A, n, x[1], h.xa, h.ya) + Half::chain(B, n, x[0], h.xb, h.yb)); }

inline float tri(float x) { x = (x + 1.0f) * 0.25f; x -= std::floor(x); return 1.0f - std::fabs(x * 4.0f - 2.0f); }   // period 4, tri(1) = 1

inline float shapeOf(int style, float u)
{
    switch (style)
    {
        case 0: return u > 0 ? sat(u) : 1.11f * sat(u * 0.74f);                       // Tube: the halves round off differently
        case 1: return clampf(u, -1.0f, 1.0f);                                        // Clip
        case 2: return sat(1.25f * u / std::sqrt(std::fabs(u) + 0.06f));              // Velvet: full, square-ish
        case 3: return 0.45f * clampf(u * 7.0f, -1.0f, 1.0f) + 0.60f * sat(u);        // Razor: an edge at the crossing
        case 4: return 1.25f * sat(std::sqrt(u * u + 0.02f) - 0.1414f);               // Octave: softly folded up
        case 5: return std::min(std::fabs(u), 1.0f) * 1.1f;                           // Rectify
        case 6: return 0.80f * sinp(0.5f * u) + 0.30f * sinp(u * 0.5f + 0.35f * sat(u * u));            // Skew
        case 7: return sinp(0.5f * u);                                                // Sine Fold
        case 8: return tri(u);                                                        // Tri Fold
        default: return sinp(0.62f * tri(1.35f * sinp(0.55f * u) + 0.35f * u));       // Shatter: three folders in a row
    }
}

struct DriveFx
{
    static constexpr int kSteps = 19;                  // 0 .. 36 dB in 2 dB steps
    float comp[kNumDrive][kSteps];                     // loudness of each curve at each drive, worked out once
    Half u1[2], u2[2], d1[2], d2[2];
    OnePole dc, tn;
    float g_ = 1, cm_ = 1, wet_ = 0;                   // where the last stretch ended

    DriveFx()
    {
        for (int s = 0; s < kNumDrive; ++s) for (int k = 0; k < kSteps; ++k)
        {
            const float g = dbToGain((float)k * 2.0f);
            double in = 0, out = 0, mean = 0; const int n = 900;
            for (int i = 0; i < n; ++i)                // three partials with a decay: something like a played note
            {
                const float t = (float)i / (float)n, a = 0.55f * std::exp(-2.6f * t);
                const float x = a * (0.62f * sinp(t * 46.0f) + 0.25f * sinp(t * 91.7f + 0.3f) + 0.13f * sinp(t * 233.0f));
                const float y = shapeOf(s, x * g);
                in += x * x; out += y * y; mean += y;
            }
            mean /= n;
            comp[s][k] = (float)std::sqrt(in / std::max(out - mean * mean * n, 1e-9)) * (s == 4 || s == 5 ? 1.0f + 0.045f * (float)k : 1.0f);
        }
    }
    void clear() { for (int c = 0; c < 2; ++c) { u1[c].clear(); u2[c].clear(); d1[c].clear(); d2[c].clear(); } dc.clear(); tn.clear(); }

    // The dry part goes through the same up and down filters, so Mix never combs.
    void run(float* const* io, const float* e, int n, float fs, int style, float driveDb, float grip, float push, float tone, float mix, bool audioRate = false)
    {
        const float dcK = poleK(4.0f, fs);
        const bool folds = style >= 4;                 // Push reaches further where an offset makes a new sound
        if (audioRate)
        {
            const float gr = grip * grip * 0.16f, pu = push * (folds ? 0.8f : 0.35f), off = shapeOf(style, pu);
            float gs[kChunk], cms[kChunk], wets[kChunk], maxWet = 0.0f;
            for (int j = 0; j < n; ++j)
            {
                const float db = clampf(driveDb * e[j], 0.0f, 36.0f), f = db * 0.5f;
                const int k = std::min((int)f, kSteps - 2);
                gs[j] = fastExp2(db * 0.16609640f);
                cms[j] = (comp[style][k] + (f - (float)k) * (comp[style][k + 1] - comp[style][k])) * 0.94f;
                wets[j] = clampf(db * 0.25f, 0.0f, 1.0f);
                maxWet = std::max(maxWet, wets[j]);
            }
            const float amt = std::fabs(tone) * maxWet;
            const float tk = amt > 0.001f ? poleK(tone < 0 ? 16000.0f * fastExp2(-4.4f * amt) : 20.0f * fastExp2(5.6f * amt), fs) : 0.0f;
            for (int c = 0; c < 2; ++c)
                for (int j = 0; j < n; ++j)
                {
                    const float g = gs[j], cm = cms[j], wet = wets[j];
                    float a[2], b[4], q[2];
                    up2(u1[c], kHA8, kHB8, 4, io[c][j], a);
                    up2(u2[c], kHA4, kHB4, 2, a[0], b); up2(u2[c], kHA4, kHB4, 2, a[1], b + 2);
                    for (float& x : b)
                    {
                        float v = x;
                        if (gr > 0.0f) { const float s = v * v; v *= s / (s + gr * gr); }
                        const float y = (shapeOf(style, v * g + pu) - off) * cm;
                        x += mix * wet * (y - x);
                    }
                    q[0] = down2(d2[c], kHA4, kHB4, 2, b); q[1] = down2(d2[c], kHA4, kHB4, 2, b + 2);
                    float y = down2(d1[c], kHA8, kHB8, 4, q);
                    y -= dc.lp(c, y, dcK);
                    if (amt > 0.001f)
                    {
                        const float l = tn.lp(c, y, tk);
                        const float t = std::min(1.0f, std::fabs(tone) * wet * 20.0f) * mix;
                        if (t > 0.0f) y += t * ((tone < 0 ? l : y - l) - y);
                    }
                    io[c][j] = y;
                }
            g_ = gs[n - 1]; cm_ = cms[n - 1]; wet_ = wets[n - 1];
            return;
        }
        for (int i = 0; i < n; i += 8)
        {
            const int m = std::min(8, n - i);
            const float db = clampf(driveDb * e[i], 0.0f, 36.0f), f = db * 0.5f;
            const int k = std::min((int)f, kSteps - 2);
            const float gT = fastExp2(db * 0.16609640f);
            const float gr = grip * grip * 0.16f, pu = push * (folds ? 0.8f : 0.35f);
            const float wetT = clampf(db * 0.25f, 0.0f, 1.0f);     // no drive = no curve at all
            const float cmT = (comp[style][k] + (f - (float)k) * (comp[style][k + 1] - comp[style][k])) * 0.94f;
            const float off = shapeOf(style, pu);
            const float amt = std::fabs(tone) * wetT, im = 1.0f / (float)m;
            const float dg = (gT - g_) * im, dc1 = (cmT - cm_) * im, dw = (wetT - wet_) * im;
            const float tk = poleK(tone < 0 ? 16000.0f * fastExp2(-4.4f * amt) : 20.0f * fastExp2(5.6f * amt), fs);
            for (int c = 0; c < 2; ++c)
                for (int j = i; j < i + m; ++j)
                {
                    const float s1 = (float)(j - i + 1), g = g_ + dg * s1, cm = cm_ + dc1 * s1, wet = wet_ + dw * s1;
                    float a[2], b[4], q[2];
                    up2(u1[c], kHA8, kHB8, 4, io[c][j], a);
                    up2(u2[c], kHA4, kHB4, 2, a[0], b); up2(u2[c], kHA4, kHB4, 2, a[1], b + 2);
                    for (float& x : b)
                    {
                        float v = x;
                        if (gr > 0.0f) { const float s = v * v; v *= s / (s + gr * gr); }
                        const float y = (shapeOf(style, v * g + pu) - off) * cm;
                        x += mix * wet * (y - x);
                    }
                    q[0] = down2(d2[c], kHA4, kHB4, 2, b); q[1] = down2(d2[c], kHA4, kHB4, 2, b + 2);
                    float y = down2(d1[c], kHA8, kHB8, 4, q);
                    y -= dc.lp(c, y, dcK);
                    const float l = tn.lp(c, y, tk);
                    if (amt > 0.001f) { const float t = std::min(1.0f, amt * 20.0f) * mix; y += t * ((tone < 0 ? l : y - l) - y); }
                    io[c][j] = y;
                }
            g_ = gT; cm_ = cmT; wet_ = wetT;
        }
    }
};

// --------------------------------------------------------------------------------------------------------- NOISE
struct NoiseFx
{
    Rng r[2], ev;
    float p[2][7] = {}, br[2] = {}, hold[2] = {}, pop[2] = {}, popV[2] = {}, slow = 0, slowT = 0, gust = 0.5f, gustT = 0.5f;
    Svf lo, hi, res;
    double hum = 0, mach = 0;
    OnePole op;
    NoiseFx() { r[0].s = 12345; r[1].s = 987654321; ev.s = 55555; }
    void clear() { lo.clear(); hi.clear(); res.clear(); op.clear(); pop[0] = pop[1] = popV[0] = popV[1] = 0; }

    float pink(int c, float w)                         // the well-known bank of one-poles, about -3 dB an octave
    {
        float* b = p[c];
        b[0] = 0.99886f * b[0] + w * 0.0555179f; b[1] = 0.99332f * b[1] + w * 0.0750759f; b[2] = 0.96900f * b[2] + w * 0.1538520f;
        b[3] = 0.86650f * b[3] + w * 0.3104856f; b[4] = 0.55000f * b[4] + w * 0.5329522f; b[5] = -0.7616f * b[5] - w * 0.0168980f;
        const float y = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362f;
        b[6] = w * 0.115926f;
        return y * 0.20f;
    }
    // Adds noise at amp[] to io. Every type sits near the same loudness (about -14 dBFS RMS at amp 1).
    void run(float* const* io, const float* amp, int n, float fs, int type, float lowCut, float highCut, float width)
    {
        const float dt = 1.0f / fs, gl = gOf(lowCut, fs), gh = gOf(std::max(highCut, lowCut * 1.1f), fs);
        const float per = 48000.0f * dt, gBreath = gOf(1500.0f + 500.0f * gust, fs);
        const float gWind[2] = { gOf(180.0f + 900.0f * gust * gust, fs), gOf(240.0f + 900.0f * gust * gust, fs) };
        for (int i = 0; i < n; ++i)
        {
            float x[2];
            if ((i & 7) == 0)                          // slow movement: gusts, tape wobble
            {
                if (ev.uni() < 12.8f * dt) gustT = 0.15f + 0.85f * ev.uni();
                gust += 17.6f * dt * (gustT - gust);
                if (ev.uni() < 40.0f * dt) slowT = ev.bi();
                slow += 72.0f * dt * (slowT - slow);
            }
            hum += 50.0 * dt; if (hum >= 1.0) hum -= 1.0;
            for (int c = 0; c < 2; ++c)
            {
                const float w = r[c].bi();
                float y = 0.0f;
                switch (type)
                {
                    case 0: y = w * 0.34f; break;
                    case 1: y = pink(c, w); break;
                    case 2: br[c] += 0.02f * per * (w * 1.6f - br[c]); y = br[c] * 1.25f; break;
                    case 3:                            // Vinyl: dust ticks, the odd pop, a breath of surface
                        if (r[c].uni() < 26.0f * dt) popV[c] += (0.25f + 1.3f * r[c].uni() * r[c].uni()) * (r[c].bi() > 0 ? 1.0f : -1.0f);
                        if (c == 0 && ev.uni() < 0.7f * dt) { popV[0] += 2.6f; popV[1] += 2.2f; }
                        pop[c] += std::min(1.0f, 0.45f * per) * (popV[c] - pop[c]); popV[c] *= 1.0f - 0.10f * per;
                        y = pop[c] * 1.5f + pink(c, w) * 0.16f; break;
                    case 4: y = (w - op.lp(c, w, 0.30f * per)) * 0.40f + pink(c, w) * 0.20f; break;                           // Tape hiss
                    case 5: y = ((w - op.lp(c, w, 0.22f * per)) * 0.36f + pink(c, w) * 0.28f) * (1.0f + 0.35f * slow); break; // Cassette
                    case 6:                            // Rain: a hiss made of drops
                        if (r[c].uni() < 900.0f * dt) { const float u = r[c].uni(); popV[c] = 0.4f + 1.5f * u * u * u; }
                        popV[c] *= 1.0f - 0.012f * per;
                        y = w * popV[c] * 0.42f + pink(c, w) * 0.30f; break;
                    case 7: y = 3.4f * res.run(c, pink(c, w), gWind[c], 0.28f).bp * (0.35f + 0.85f * gust); break;             // Wind
                    case 8:                            // Hum: mains and its overtones
                    {
                        const float h = (float)hum;
                        y = 0.24f * sinp(2 * h) + 0.15f * sinp(4 * h + 0.2f) + 0.16f * sinp(6 * h) + 0.07f * sinp(10 * h + 0.5f)
                          + 0.05f * sinp(14 * h) + w * 0.012f;
                        break;
                    }
                    case 9:                            // Static: a radio between stations
                        if (r[c].uni() < 3500.0f * dt) hold[c] = r[c].uni() < 0.3f + 0.4f * gust ? r[c].bi() : 0.0f;
                        y = hold[c] * 0.50f + w * 0.10f * (1 + slow); break;
                    case 10:                           // Machine: sampled noise stepping at a wandering rate
                        if (c == 0) { mach += (2600.0 + 1800.0 * slow) * dt; if (mach >= 1.0) { mach -= 1.0; hold[0] = r[0].bi(); hold[1] = r[1].bi(); } }
                        y = hold[c] * 0.34f; break;
                    default: y = 1.05f * res.run(c, w, gBreath, 0.55f).bp * (0.8f + 0.2f * gust) + pink(c, w) * 0.10f; break; // Breath
                }
                y = lo.run(c, y, gl, 1.2f).hp;
                x[c] = hi.run(c, y, gh, 1.2f).lp;
            }
            const float m = 0.5f * (x[0] + x[1]) * 1.25f;          // two separate noises add up 3 dB short
            io[0][i] += amp[i] * (m + width * (x[0] - m));
            io[1][i] += amp[i] * (m + width * (x[1] - m));
        }
    }
};

// -------------------------------------------------------------------------------------------------------- FILTER
struct FilterFx
{
    Svf s1, s2, v3;
    float z[2][4] = {}, ap[2][8] = {}, fb[2] = {};
    static constexpr int kComb = 16384;
    std::vector<float> comb = std::vector<float>((size_t)kComb * 2, 0.0f);
    int cw = 0;
    float f_[2] = { 0, 0 }, q_ = -1;                   // where the last stretch ended (log2 Hz, resonance)
    void clear()
    {
        s1.clear(); s2.clear(); v3.clear(); fb[0] = fb[1] = 0; q_ = -1;
        std::memset(z, 0, sizeof z); std::memset(ap, 0, sizeof ap);
    }
    void clearComb(int from, int n) { for (int i = from; i < std::min(from + n, kComb); ++i) comb[(size_t)i * 2] = comb[(size_t)i * 2 + 1] = 0; }

    static float ring(float v)                         // resonance meets a soft ceiling
    {
        const float a = std::fabs(v);
        return a < 0.7f ? v : (v > 0 ? 1.0f : -1.0f) * (0.7f + 1.3f * sat((a - 0.7f) * 0.77f));
    }
    static Svf::Out ringing(Svf& s, int c, float x, float g, float k)
    {
        const Svf::Out o = s.run(c, x, g, k);
        s.a[c] = ring(s.a[c]);
        return o;
    }

    float one(int type, int c, float x, float f, float q, float fs)     // f = cutoff in Hz, q = 0..1
    {
        switch (type)
        {
            default:
            case 0: return ringing(s1, c, x, gOf(f, fs), 1.42f - 1.36f * q).lp * (1.0f - 0.30f * q);
            case 1: { const float g = gOf(f, fs); return s2.run(c, ringing(s1, c, x, g, 1.42f - 1.36f * q).lp, g, 1.30f - 0.3f * q).lp * (1.0f - 0.25f * q); }
            case 2: case 3:                            // four poles with tanh; Acid = softer slope, fiercer squelch
            {
                const float g = gOf(f, fs), i1 = 1.0f / (1.0f + g), G = g * i1, k = (type == 2 ? 4.0f : 4.4f) * q;
                float* s = z[c];
                const float S = ((s[0] * G + s[1]) * G + s[2]) * G + s[3], G4 = G * G * G * G;
                const float est = (G4 * x + S * i1) / (1.0f + k * G4);
                float u = type == 2 ? sat(x * (1.0f + 0.55f * k) - k * est) : 1.2f * sat(0.83f * x * (1.0f + 0.5f * k) - k * sat(est * 1.25f));
                float tap = 0;
                for (int j = 0; j < 4; ++j) { const float v = (u - s[j]) * G, y = v + s[j]; s[j] = y + v; u = y; if (j == 2) tap = y; }
                return type == 2 ? u : (0.45f * u + 0.60f * tap) * (1.0f - 0.25f * q);
            }
            case 4: return ringing(s1, c, x, gOf(f, fs), 1.42f - 1.34f * q).hp * (1.0f - 0.25f * q);
            case 5: { const float g = gOf(f, fs); return s2.run(c, ringing(s1, c, x, g, 1.42f - 1.34f * q).hp, g, 1.3f - 0.3f * q).hp * (1.0f - 0.2f * q); }
            case 6:                                    // Scream HP: driven, the resonance leans into the next stage
            {
                const Svf::Out o = s1.run(c, sat(x * 1.7f) * 0.72f, gOf(f, fs), 1.35f - 1.33f * q);
                s1.a[c] = 0.8f * sat(s1.a[c] * 1.25f);
                return sat(o.hp + 0.35f * q * o.bp);
            }
            case 7: { const float k = 1.5f - 1.40f * q; return ringing(s1, c, x, gOf(f, fs), k).bp * (0.95f + 0.1f * q) * (k + 0.35f); }
            case 8: { const float k = 1.4f - 1.22f * q, g = gOf(f, fs); return s2.run(c, ringing(s1, c, x, g, k).bp * (k + 0.2f), g, k).bp * (k + 0.2f) * 1.15f; }
            case 9: { const Svf::Out o = s1.run(c, x, gOf(f, fs), 2.2f - 1.9f * q); return o.lp + o.hp; }
            case 10: { const float k = 0.9f - 0.72f * q; return (x + (1.3f + 2.0f * q) * k * ringing(s1, c, x, gOf(f, fs), k).bp) * (0.86f - 0.18f * q); }
            case 11: case 12: case 13:                 // all-pass chains, solved without a delay in the loop
            {
                const int N = type == 11 ? 4 : 8;
                float* s = ap[c];
                float B = 1.0f, S = 0.0f, gg[8];
                for (int j = 0; j < N; ++j)            // y = 2 lp - x, lp = G (x - s) + s
                {
                    const float g = gOf(f * (0.55f + 0.20f * (float)j * (N == 4 ? 2.0f : 1.0f)), fs), G = g / (1.0f + g);
                    gg[j] = G;
                    S = S * (2 * G - 1) + 2 * (1 - G) * s[j]; B *= 2 * G - 1;
                }
                const float k = type == 13 ? -0.88f * q - 0.06f : 0.80f * q;
                const float u = (x - k * S) / (1.0f + k * B);
                float y = u;
                for (int j = 0; j < N; ++j) { const float v = gg[j] * (y - s[j]), l = v + s[j]; s[j] = l + v; y = 2 * l - y; }
                return type == 13 ? 0.62f * (x - y) * (1.0f - 0.25f * q) : 0.58f * (x + y);
            }
            case 14:                                   // Comb: a tuned string
            {
                const float d = clampf(fs / f - 0.33f, 2.0f, (float)(kComb - 8));
                const int i = (int)d; const float fr = d - (float)i;
                const float* b = comb.data() + c;
                const float a0 = b[((cw - i) & (kComb - 1)) * 2], a1 = b[((cw - i - 1) & (kComb - 1)) * 2];
                const float v = a0 + fr * (a1 - a0);
                fb[c] += 0.75f * (v - fb[c]);
                comb[(size_t)cw * 2 + (size_t)c] = ring(x + fb[c] * (0.35f + 0.62f * q));
                return 0.62f * (x + v * 0.9f) * (1.0f - 0.35f * q);
            }
            case 15:                                   // Vowel: the cutoff walks through oo - oh - ah - eh - ee
            {
                static const float F[5][3] = { { 320, 800, 2400 }, { 460, 880, 2600 }, { 760, 1200, 2700 }, { 560, 1800, 2600 }, { 300, 2300, 3100 } };
                const float p = clampf((fastLog2(f) - 7.0f) * 0.571f, 0.0f, 3.999f);
                const int i = (int)p; const float t = p - (float)i, k = 0.30f - 0.22f * q;
                const auto fq = [&](int j) { return gOf(F[i][j] + t * (F[i + 1][j] - F[i][j]), fs); };
                return 1.45f * (k + 0.12f) * (2.2f * s1.run(c, x, fq(0), k).bp + 2.0f * s2.run(c, x, fq(1), k).bp + 1.5f * v3.run(c, x, fq(2), k).bp) + 0.05f * x;
            }
        }
    }
    void run(float* const* io, const float* e, int n, float fs, int type, float cutoff, float reso, float spread, float resMod, bool audioRate = false)
    {
        const float base = std::log2(cutoff), top = std::log2(std::min(21000.0f, fs * 0.45f));
        if (audioRate)
        {
            float q1 = reso, t0 = base, t1 = base;
            for (int i = 0; i < n; ++i)
            {
                const float ee = e[i];
                const float fl = base - 7.0f * (1.0f - ee);
                q1 = clampf(reso + (resMod > 0 ? resMod * ee : -resMod * (1.0f - ee)), 0.0f, 1.0f);
                t0 = clampf(fl + spread * 2.0f, 4.35f, top);
                t1 = clampf(fl - spread * 2.0f, 4.35f, top);
                const float f0 = fastExp2(t0), f1 = spread == 0.0f ? f0 : fastExp2(t1);
                io[0][i] = one(type, 0, io[0][i], f0, q1, fs);
                io[1][i] = one(type, 1, io[1][i], f1, q1, fs);
                cw = (cw + 1) & (kComb - 1);
            }
            q_ = q1; f_[0] = t0; f_[1] = t1;
            return;
        }
        for (int i = 0; i < n; i += 8)
        {
            const int m = std::min(8, n - i);
            const float ee = e[i + m - 1];             // Res Mod: + more resonance where the curve is high, - where it is low
            const float fl = base - 7.0f * (1.0f - ee), q1 = clampf(reso + (resMod > 0 ? resMod * ee : -resMod * (1.0f - ee)), 0.0f, 1.0f);
            const float t[2] = { clampf(fl + spread * 2.0f, 4.35f, top), clampf(fl - spread * 2.0f, 4.35f, top) };
            if (q_ < 0) { q_ = q1; f_[0] = t[0]; f_[1] = t[1]; }
            const float im = 1.0f / (float)m, dq = (q1 - q_) * im;
            const float r0 = fastExp2(f_[0]), r1 = fastExp2(f_[1]), d0 = (fastExp2(t[0]) - r0) * im, d1 = (fastExp2(t[1]) - r1) * im;
            for (int j = 0; j < m; ++j)
            {
                const float s = (float)(j + 1), q = q_ + dq * s;
                io[0][i + j] = one(type, 0, io[0][i + j], r0 + d0 * s, q, fs);
                io[1][i + j] = one(type, 1, io[1][i + j], r1 + d1 * s, q, fs);
                cw = (cw + 1) & (kComb - 1);
            }
            q_ = q1; f_[0] = t[0]; f_[1] = t[1];
        }
    }
};

// --------------------------------------------------------------------------------------------------------- CRUSH
struct CrushFx
{
    float held[2] = {}, ph = 0, pk = 0.05f;
    Svf pre, post;
    void clear() { held[0] = held[1] = 0; ph = 0; pre.clear(); post.clear(); }
    void run(float* const* io, const float* e, int n, float fs, float bits, float rate, float crunch, int aim, float soft, bool audioRate = false)
    {
        const float relK = 1.0f - std::exp(-1.0f / (0.30f * fs)), top = std::log2(fs), lr = std::log2(std::min(rate, fs));
        const int stride = audioRate ? 1 : 8;
        for (int i = 0; i < n; i += stride)
        {
            const int m = std::min(stride, n - i);
            const float eb = aim <= 1 ? e[i] : 1.0f, er = aim == 0 || aim == 2 ? e[i] : 1.0f, ec = aim == 0 || aim == 3 ? e[i] : 1.0f;
            const float b = 16.0f - (16.0f - bits) * eb, levels = fastExp2(b - 1.0f), inv = 1.0f / levels;
            const float f = fastExp2(top + (lr - top) * er), step = std::min(1.0f, f / fs);
            const float cdb = crunch * 27.0f * ec;
            const bool doBits = b < 15.95f, doRate = step < 0.985f, doWrap = cdb > 0.05f;
            const float g = doWrap ? fastExp2(cdb * 0.1661f) : 1.0f, g2 = g * g;
            const float cg = doWrap ? 1.0f / std::sqrt(g2 * 4.0f / (g2 + 3.0f)) : 1.0f;        // wrapping stops getting louder after ~9 dB
            const float gf = (doRate && soft > 0.0f) ? gOf(clampf(f * 0.45f, 40.0f, fs * 0.46f), fs) : 0.0f;
            for (int j = i; j < i + m; ++j)
            {
                ph += step;
                const bool tick = ph >= 1.0f;
                float fr = 0;
                if (tick) { ph -= 1.0f; fr = clampf(ph / step, 0.0f, 1.0f); }
                const float a = std::max(std::fabs(io[0][j]), std::fabs(io[1][j]));
                pk = a > pk ? a : pk + relK * (std::max(a, 0.003f) - pk);
                for (int c = 0; c < 2; ++c)
                {
                    float x = io[c][j];
                    if (doWrap)                        // runs off the top, comes back at the bottom
                    {
                        const float s = 0.7f / std::max(pk, 0.02f);
                        float u = x * s * g;
                        u -= 2.0f * std::floor(0.5f * (u + 1.0f));
                        x = u * cg / s;
                    }
                    if (doRate && soft > 0.0f) x += soft * (pre.run(c, x, gf, 1.2f).lp - x);
                    if (doBits)                        // steps sized to the sound's own level, so tails crush and do not vanish
                    {
                        const float s = pk * 1.02f + 1e-5f;
                        x = std::floor(x / s * levels + 0.5f) * inv * s;
                    }
                    float y = x;
                    if (doRate)
                    {
                        const float old = held[c];
                        if (tick) held[c] = x;
                        y = tick ? old + fr * (x - old) : old;             // the step lands between two frames
                        if (soft > 0.0f) y += soft * (post.run(c, y, gf, 1.2f).lp - y);
                    }
                    io[c][j] = y;
                }
            }
        }
    }
};

// -------------------------------------------------------------------------------------------------------- VOLUME
struct VolumeFx
{
    float env = 0, fast = 0, slow = 0, body = 0, g = 1;
    void clear() { env = fast = slow = body = 0; g = 1; }
    // squeeze: a soft-knee compressor with its own make-up; punch / body: lift or cut the hit and what follows it
    void dynamics(float* const* io, int n, float fs, float squeeze, float punch, float bodyAmt)
    {
        const float k = 1.0f / fs;
        const float aF = 1 - std::exp(-k / 0.0008f), rF = 1 - std::exp(-k / 0.045f), aS = 1 - std::exp(-k / 0.018f), aB = 1 - std::exp(-k / 0.30f);
        const float aC = 1 - std::exp(-k * 8 / 0.004f), rC = 1 - std::exp(-k * 8 / 0.11f), gK = 1 - std::exp(-k / 0.0012f);
        const float thr = -8.0f - 22.0f * squeeze, slope = 0.50f + 0.38f * squeeze;
        const float make = squeeze * (-10.0f - thr) * slope * 0.80f;
        for (int i = 0; i < n; i += 8)
        {
            const int m = std::min(8, n - i);
            float pkv = 0;
            for (int j = i; j < i + m; ++j)
            {
                const float a = std::max(std::fabs(io[0][j]), std::fabs(io[1][j]));
                pkv = std::max(pkv, a);
                fast += (a > fast ? aF : rF) * (a - fast); slow += (a > slow ? aS : rF) * (a - slow); body += (a > body ? aF : aB) * (a - body);
            }
            float db = 0;
            if (squeeze > 0.001f)
            {
                const float ov = 6.0206f * fastLog2(pkv + 1e-6f) - thr + 5.0f;
                const float want = ov <= 0 ? 0 : (ov < 10 ? ov * ov * 0.05f : ov - 5.0f) * slope;
                env += (want > env ? aC : rC) * (want - env);
                db += make - env * std::min(1.0f, squeeze * 5.0f);
            }
            const float lf = fastLog2(fast + 1e-4f);
            if (punch != 0.0f) db += punch * clampf(6.0206f * (lf - fastLog2(slow + 1e-4f)), 0.0f, 12.0f) * 1.1f;
            if (bodyAmt != 0.0f) db += bodyAmt * clampf(6.0206f * (fastLog2(body + 1e-4f) - lf), 0.0f, 14.0f) * 0.9f;
            const float t = fastExp2(clampf(db, -30.0f, 24.0f) * 0.1660964f);
            for (int j = i; j < i + m; ++j) { g += gK * (t - g); io[0][j] *= g; io[1][j] *= g; }
        }
    }
};

// ----------------------------------------------------------------------------------------------------------- PAN
struct PanFx
{
    static constexpr int kSize = 16384;
    std::vector<float> d = std::vector<float>((size_t)kSize * 2, 0.0f);
    int w = 0;
    float dl[2] = { 0, 0 };
    void clear() { dl[0] = dl[1] = 0; }
    void run(float* const* io, const float* pos, int n, float fs, float haas, float ms, int law, float trim)
    {
        const float maxd = ms * 0.001f * fs, k = 1.0f - std::exp(-1.0f / (0.004f * fs)), lev = 1.0f - haas;
        for (int i = 0; i < n; ++i)
        {
            const float p = clampf(pos[i], -1.0f, 1.0f), a = p * lev;
            float l = io[0][i], r = io[1][i];
            if (law == 0)                              // Balance: equal power
            {
                l *= sinp(0.25f * (1.0f - a)) * 1.41421356f; r *= sinp(0.25f * (1.0f + a)) * 1.41421356f;
            }
            else                                       // both sides travel together: nothing is lost at the ends
            {
                const float c = std::fabs(a), m = 0.70710678f * (l + r), s = 1.0f - c;
                const float nl = l * s + (a < 0 ? m * c : 0.0f), nr = r * s + (a > 0 ? m * c : 0.0f);
                l = nl; r = nr;
            }
            d[(size_t)w * 2] = l; d[(size_t)w * 2 + 1] = r;
            dl[0] += k * (std::max(0.0f, p) * haas * maxd - dl[0]);           // to the right = the left ear hears it later
            dl[1] += k * (std::max(0.0f, -p) * haas * maxd - dl[1]);
            if (dl[0] > 0.01f || dl[1] > 0.01f)
            {
                float o[2];
                for (int c = 0; c < 2; ++c)
                {
                    const float x = std::min(dl[c], (float)(kSize - 4));
                    const int q = (int)x; const float f = x - (float)q;
                    const float y0 = d[(size_t)((w - q) & (kSize - 1)) * 2 + (size_t)c], y1 = d[(size_t)((w - q - 1) & (kSize - 1)) * 2 + (size_t)c];
                    o[c] = y0 + f * (y1 - y0);
                }
                l = o[0]; r = o[1];
            }
            w = (w + 1) & (kSize - 1);
            io[0][i] = l * trim; io[1][i] = r * trim;
        }
    }
};

// --------------------------------------------------------------------------------------------------------- WIDTH
struct WidthFx
{
    static constexpr int kSize = 4096;
    float b[4][kSize] = {};
    int w = 0;
    Svf hp;
    OnePole low, low2, air;
    void clear() { std::memset(b, 0, sizeof b); hp.clear(); low.clear(); low2.clear(); air.clear(); }
    float ap(int i, float x, int len, float g)
    {
        const float d = b[i][(w - len) & (kSize - 1)], v = x - g * d;
        b[i][w] = v;
        return d + g * v;
    }
    void run(float* const* io, const float* e, int n, float fs, float width, float monoHz, float space, float trim, float airAmt)
    {
        const float s = std::min(fs / 48000.0f, 4.0f);
        const int L[4] = { (int)(149 * s), (int)(311 * s), (int)(557 * s), (int)(887 * s) };
        const float g = gOf(260.0f, fs), mk = poleK(monoHz, fs), ak = poleK(3500.0f, fs);
        for (int i = 0; i < n; ++i)
        {
            const float l = io[0][i], r = io[1][i], m = 0.5f * (l + r);
            float sd = 0.5f * (l - r);
            if (space > 0.0f)                          // a side made from the middle: it cancels in mono
            {
                float a = m;
                for (int j = 0; j < 4; ++j) a = ap(j, a, L[j], 0.55f);
                w = (w + 1) & (kSize - 1);
                sd += space * 0.75f * hp.run(0, a, g, 1.3f).hp;
            }
            sd *= width * e[i];
            if (monoHz > 21.0f) { float y = sd - low.lp(0, sd, mk); y -= low2.lp(0, y, mk); sd = y; }
            if (airAmt != 0.0f) sd += airAmt * 1.4f * (sd - air.lp(0, sd, ak));      // treble of the sides only
            io[0][i] = (m + sd) * trim; io[1][i] = (m - sd) * trim;
        }
    }
};

}  // namespace cvz
