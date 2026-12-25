// cvz_engine.h - Curvez: the clock, the eight curves and the chain.
//
//   in -> (BENT Loop) -> place 1 .. place 8 -> Mix with the untouched sound -> Level guard -> Output -> ceiling -> out
//
// Every place holds one shaper:  split into lows / mids / highs (if Band asks for it) -> effect on that part, moved by the
// curve -> blend (Mix) -> the other part added back. A shaper with Mix at 0 costs nothing.
//
// The curve of a shaper:  position = the MPC's song position / Length (Run = Loop), or the time since the last hit in the
// sound (Hit, Hit Loop)  ->  Shift  ->  height 0..1  ->  Depth  ->  times the envelope (Env).
//
// The filters of the split and of DRIVE's oversampling turn the phase, so the untouched sound and the other part take the
// same turns: a half-way Mix blends and does not comb. Threads: audio thread only, except Shared (relaxed atomics).
// SPDX-License-Identifier: MIT
#pragma once

#include <atomic>
#include <memory>

#include "cvz_dsp.h"

namespace cvz {

struct Settings { float v[kNumSound]; };

struct Clock { double beat = 0, bpm = 120, beatsPerBar = 4; bool playing = false; };

// Written by the screen thread (points) and the audio thread (heads); a torn picture lasts one frame.
struct Shared
{
    std::atomic<float> point[kNumShapers][kPoints];    // the drawn curves, 0..1
    std::atomic<uint32_t> version[kNumShapers];
    std::atomic<float> phase[kNumShapers], height[kNumShapers];
    std::atomic<bool> live[kNumShapers];
    std::atomic<uint32_t> beats{ 0 };                  // counts audio chunks: still = nothing to show
    Shared()
    {
        for (int s = 0; s < kNumShapers; ++s)
        {
            for (auto& p : point[s]) p.store(1.0f);
            version[s].store(0); phase[s].store(0); height[s].store(1); live[s].store(false);
        }
    }
};

// The order of the chain from the eight slot values. Whatever they hold, every shaper comes out exactly once.
inline void orderOf(const float* slots, int* out)
{
    bool used[kNumShapers] = {};
    for (int i = 0; i < kNumShapers; ++i)
    {
        const int s = (int)clampf(slots[i] + 0.5f, 0.0f, (float)(kNumShapers - 1));
        out[i] = used[s] ? -1 : s;
        used[s] = true;
    }
    for (int i = 0, f = 0; i < kNumShapers; ++i) if (out[i] < 0) { while (used[f]) ++f; out[i] = f; used[f] = true; }
}

// The phase turn of DRIVE's oversampling without its curve, for the sound that does not go through it.
struct Through
{
    Half u1[2], u2[2], d1[2], d2[2];
    void clear() { *this = Through{}; }
    float run(int c, float x)
    {
        float a[2], b[4], q[2];
        up2(u1[c], kHA8, kHB8, 4, x, a);
        up2(u2[c], kHA4, kHB4, 2, a[0], b); up2(u2[c], kHA4, kHB4, 2, a[1], b + 2);
        q[0] = down2(d2[c], kHA4, kHB4, 2, b); q[1] = down2(d2[c], kHA4, kHB4, 2, b + 2);
        return down2(d1[c], kHA8, kHB8, 4, q);
    }
};

class Engine
{
public:
    Shared shared;

    void prepare(float fs)
    {
        fs_ = clampf(fs, 8000.0f, 192000.0f);
        gateInc_ = 1.0f / (0.008f * fs_); dipInc_ = 1.0f / (0.003f * fs_);
        fine_ = 1.0f - std::exp(-1.0f / (0.0004f * fs_));
        fast_ = 1.0f - std::exp(-1.0f / (0.00005f * fs_));
        kLp_ = poleK(1500.0f, fs_); limRel_ = 1.0f - std::exp(-1.0f / (0.10f * fs_));
        sm_ = 1.0f - std::exp(-(float)kChunk / (0.015f * fs_));
        dcK_ = poleK(25.0f, fs_);
        loopLen_ = std::clamp((int)(0.0061f * fs_), kChunk, kLoopSize - 1);
        hitFast_ = 1.0f - std::exp(-1.0f / (0.0007f * fs_)); hitFall_ = 1.0f - std::exp(-1.0f / (0.025f * fs_));
        hitSlow_ = 1.0f - std::exp(-1.0f / (0.030f * fs_));
        reset();
    }

    void reset()
    {
        first_ = true;
        for (int s = 0; s < kNumShapers; ++s)
        {
            Voice& v = v_[s];
            v.gate = 0; v.dip = 1; v.awake = false; v.acc = 1; v.done = true; v.env = 0; v.ref = 0.003f; v.drift = v.driftTo = 0;
            v.band = -1; v.type = -1;
            wake(s);
        }
        time_.clear();
        std::memset(loop_, 0, sizeof loop_); std::memset(d2_, 0, sizeof d2_); loopW_ = 0; loopDc_.clear();
        std::memset(klp_, 0, sizeof klp_); eIn_ = eOut_ = 0; eN_ = 0; pIn_ = pOut_ = 0; seen_ = 0; guard_ = guardT_ = 1; lim_ = 1;
        hF_ = hS_ = 0; hitWait_ = 0; noiseRef_ = 0.1f; synced_ = false; skip_ = 0; skipCell_ = -1;
        clearing_ = 0;                                 // the comb is emptied a little at a time
    }

    void set(const Settings& s)
    {
        if (!first_ && std::memcmp(&s, &set_, sizeof s) == 0) return;
        set_ = s;
        orderOf(s.v + kSlot0, want_);
        if (first_) { std::copy(want_, want_ + kNumShapers, order_); std::copy(s.v, s.v + kNumSound, now_); first_ = false; mixAll_ = s.v[kMixAll] * 0.01f; out_ = dbToGain(s.v[kOutput]); engage_ = s.v[kEngage] >= 0.5f ? 1.0f : 0.0f; }
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n, const Clock& ck)
    {
        syncCurves();
        if (clearing_ < FilterFx::kComb) { filter_.clearComb(clearing_, 2048); clearing_ += 2048; }
        beatInc_ = clampd(ck.bpm, 20.0, 999.0) / (60.0 * (double)fs_);
        bar_ = clampd(ck.beatsPerBar, 0.25, 64.0);
        if (ck.playing && std::isfinite(ck.beat))
        {
            const double err = ck.beat - pos_;
            if (!synced_ || err > 0.01 || err < -0.01) pos_ = ck.beat; else pos_ += err * 0.02;
            synced_ = true;
        }
        else synced_ = false;                          // stopped: the curves keep running at the project's tempo
        for (int p = 0; p < n; )
        {
            const int m = std::min(kChunk, n - p);
            chunk(inL + p, inR + p, outL + p, outR + p, m);
            p += m;
        }
    }

    // For the tests and the picture.
    const Curve& curveOf(int s) const { return v_[s].curve; }
    double lengthBeats(int s) const
    {
        const Len& l = kLengths[std::clamp((int)(set_.v[P(s, fLength)] + 0.5f), 0, kNumLengths - 1)];
        return l.beats < 0 ? -(double)l.beats * bar_ : (double)l.beats;
    }

private:
    struct Voice
    {
        Curve curve; Table table;
        int ix = -1; float smooth = -1; bool once = false; uint32_t ver = ~0u;
        double acc = 1; bool done = true;              // position in cycles when it runs from hits (or in Hz)
        float gate = 0, dip = 1, mix = 0, depth = 1; bool awake = false;
        int band = -1, type = -1;
        float d1[3] = {}, d2[3] = {};                  // two one-poles that take the edge off hard steps
        float env = 0, ref = 0.003f, drift = 0, driftTo = 0;
        double ph[kChunk], cyc = 48000, hz = 0;        // cyc: frames per cycle, hz: effective rate
        Split split; Svf ap1, ap2;
        float dl[2][2] = {};
    };

    static double clampd(double x, double lo, double hi) { return x > lo ? (x < hi ? x : hi) : lo; }
    static double frac(double x) { return x - std::floor(x); }
    float val(int s, int f) const { return now_[P(s, f)]; }
    int pick(int s, int f) const { return (int)(set_.v[P(s, f)] + 0.5f); }

    void wake(int s)                                   // a shaper that was idle starts with empty filters
    {
        Voice& v = v_[s];
        v.split.clear(); v.ap1.clear(); v.ap2.clear(); std::memset(v.dl, 0, sizeof v.dl);
        v.d1[0] = v.d1[1] = v.d2[0] = v.d2[1] = 1.0f; v.d1[2] = v.d2[2] = 0.0f;
        switch (s)
        {
            case kTime: time_.clear(); wow_[0] = wow_[1] = back_[0] = back_[1] = 0; std::memset(restDl_, 0, sizeof restDl_); break;
            case kDrive: drive_.clear(); thruRest_.clear(); thruDry_.clear(); break;
            case kNoise: noise_.clear(); break;
            case kFilter: filter_.clear(); break;
            case kCrush: crush_.clear(); break;
            case kVolume: volume_.clear(); break;
            case kPan: pan_.clear(); break;
            default: width_.clear(); break;
        }
    }

    void syncCurves()                                  // at most one curve per call
    {
        for (int k = 0; k < kNumShapers; ++k)
        {
            const int s = (nextCurve_ + k) % kNumShapers;
            Voice& v = v_[s];
            const int ix = pick(s, fCurve);
            const float sm = s == kTime ? 0.0f : set_.v[P(s, fSmooth)] * 0.01f;
            const uint32_t ver = ix == 0 ? shared.version[s].load(std::memory_order_acquire) : 0u;
            const bool once = pick(s, fRun) == 1;
            if (ix == v.ix && sm == v.smooth && ver == v.ver && once == v.once) continue;
            float pts[kPoints];
            if (ix == 0) for (int i = 0; i < kPoints; ++i) pts[i] = clampf(shared.point[s][i].load(std::memory_order_relaxed), 0.0f, 1.0f);
            buildCurve(v.curve, s, ix, pts);
            v.table.build(v.curve, sm, once);
            v.ix = ix; v.once = once; v.smooth = sm; v.ver = ver;
            nextCurve_ = (s + 1) % kNumShapers;
            break;
        }
    }

    // --- where every curve stands, for each frame of this chunk
    void phases(int s, int n, int hit, bool bend)
    {
        Voice& v = v_[s];
        const Len& l = kLengths[std::clamp(pick(s, fLength), 0, kNumLengths - 1)];
        const double speed = (double)kSpeeds[std::clamp((int)(set_.v[kSpeed] + 0.5f), 0, kNumSpeeds - 1)];
        const double maxHz = std::min(5240.0, (double)fs_ * 0.25);
        double hz = l.hz > 0 ? (double)l.hz * speed : beatInc_ * (double)fs_ * speed / lengthBeats(s);
        const bool clamped = hz > maxHz;
        if (clamped) hz = maxHz;
        const double inc = hz / (double)fs_;
        v.hz = hz;
        v.cyc = inc > 1e-12 ? 1.0 / inc : (double)fs_;
        const double shift = (double)val(s, fShift) * 0.01, off = 1.0 - shift + (bend ? (double)v.drift : 0.0);
        const int run = pick(s, fRun);
        if (run == 0) v.done = false;
        if (run == 0 && l.hz <= 0 && !clamped)
        {
            const double p = (pos_ + (bend ? skip_ : 0.0)) / lengthBeats(s) * speed;
            for (int i = 0; i < n; ++i) v.ph[i] = frac(p + inc * i + off);
            v.acc = frac(p + inc * n);
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            if (i == hit && run != 0) { v.acc = 0; v.done = false; }
            v.ph[i] = v.done ? -1.0 : frac(v.acc + off + 1e-12);
            if (v.done) continue;
            v.acc += inc;
            if (v.acc >= 1.0) { if (run == 1) { v.done = true; v.acc = 1.0; } else v.acc -= std::floor(v.acc); }
        }
    }

    float height(int s, double ph, bool bend, float leak) const     // curve value with the bends that act on curves
    {
        const Voice& v = v_[s];
        const bool rest = ph < 0.0;                    // Hit: the curve has ended and rests at its last point
        if (rest) ph = frac(0.999999 - (double)val(s, fShift) * 0.01);
        if (!bend) return v.table.at(ph);
        const int patch = (int)(set_.v[kPatch] + 0.5f);
        if (patch == 1) ph = 0.999999 - ph;
        float y = v.table.at(ph);
        const float cross = now_[kCross] * 0.01f;
        if (cross > 0.0f) { const int o = (s + 1) % kNumShapers; const double q = v_[o].ph[0]; if (q >= 0) y += cross * (v_[o].table.at(q) - y); }
        if (patch == 2) y = 1.0f - y;
        return stepped(y + leak);
    }
    float stepped(float y) const
    {
        const float st = now_[kStep] * 0.01f;
        if (st > 0.0f) { const float lv = 2.0f + 30.0f * (1.0f - st) * (1.0f - st); y = std::floor(y * lv + 0.5f) / lv; }
        return clampf(y, 0.0f, 1.0f);
    }

    void envelope(int s, const float* const* x, int n, float* a)    // 0..1 against the sound's own recent peak
    {
        Voice& v = v_[s];
        const float ka = 1.0f - std::exp(-1000.0f / (val(s, fAttack) * fs_)), kr = 1.0f - std::exp(-1000.0f / (val(s, fRelease) * fs_));
        const float kd = 1.0f - std::exp(-1.0f / (3.0f * fs_));
        for (int i = 0; i < n; ++i)
        {
            const float p = std::max(std::fabs(x[0][i]), std::fabs(x[1][i]));
            v.env += (p > v.env ? ka : kr) * (p - v.env);
            v.ref = std::max(v.ref + kd * (0.0032f - v.ref), v.env);
            a[i] = v.env / v.ref;
        }
    }

    void chunk(const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const float* t = set_.v;
        const float k = n == kChunk ? sm_ : sm_ * (float)n / (float)kChunk;
        for (int i = 0; i < kNumSound; ++i) { const float d = t[i] - now_[i]; now_[i] = std::fabs(d) < 1e-4f ? t[i] : now_[i] + k * d; }

        float raw[2][kChunk], x[2][kChunk], dry[2][kChunk], r[2][kChunk];
        for (int i = 0; i < n; ++i)
        {
            raw[0][i] = std::isfinite(inL[i]) ? clampf(inL[i], -8.0f, 8.0f) : 0.0f;
            raw[1][i] = std::isfinite(inR[i]) ? clampf(inR[i], -8.0f, 8.0f) : 0.0f;
        }
        for (int c = 0; c < 2; ++c) { std::copy(raw[c], raw[c] + n, x[c]); std::copy(raw[c], raw[c] + n, dry[c]); }   // n, not kChunk: the rest was never filled

        // hits in the sound
        int hit = -1;
        for (int i = 0; i < n; ++i)
        {
            const float a = std::max(std::fabs(raw[0][i]), std::fabs(raw[1][i]));
            hF_ += (a > hF_ ? hitFast_ : hitFall_) * (a - hF_); hS_ += hitSlow_ * (hF_ - hS_);
            noiseRef_ = std::max(a, noiseRef_);
            if (hitWait_ > 0) --hitWait_;
            else if (hF_ > 0.005f && hF_ > 1.8f * hS_ + 0.003f) { hit = i; hitWait_ = (int)(0.07f * fs_); }
        }
        noiseRef_ += (float)n / (4.0f * fs_) * (0.1f - noiseRef_);

        const bool bend = t[kBend] >= 0.5f;
        if (bend) bends(n);

        // BENT Loop: the end of the chain soldered back to its beginning
        if (bend && now_[kLoop] > 0.0f)
        {
            const float g = now_[kLoop] * 0.0118f;
            for (int i = 0; i < n; ++i) for (int c = 0; c < 2; ++c) x[c][i] += g * loop_[c][(loopW_ + i - loopLen_) & (kLoopSize - 1)];
        }

        const bool needDry = t[kMixAll] < 99.95f || mixAll_ < 0.9995f;
        bool moving = false;
        for (int p = 0; p < kNumShapers; ++p) moving |= order_[p] != want_[p];
        bool closed = true;
        for (int s = 0; s < kNumShapers; ++s)
        {
            const bool on = t[P(s, fOn)] >= 0.5f && (t[P(s, fMix)] > 0.02f || v_[s].mix > 0.0005f) && v_[s].ix >= 0;
            live_[s] = on;
            if (on || v_[s].gate > 0.0f || (bend && now_[kCross] > 0.0f) || pick(s, fRun) != 0 || kLengths[std::clamp(pick(s, fLength), 0, kNumLengths - 1)].hz > 0) phases(s, n, hit, bend);
            if (v_[s].gate > 0.0f) closed = false;
        }
        if (moving && closed) { std::copy(want_, want_ + kNumShapers, order_); moving = false; }

        float* xp[2] = { x[0], x[1] };
        for (int p = 0; p < kNumShapers; ++p) place(order_[p], xp, dry, r, n, live_[order_[p]] && !moving, bend, needDry);

        if (bend && now_[kLoop] > 0.0f)
            for (int i = 0; i < n; ++i) for (int c = 0; c < 2; ++c)
            {
                const float y = x[c][i];
                loop_[c][(loopW_ + i) & (kLoopSize - 1)] = sat((y - loopDc_.lp(c, y, dcK_)) * 1.2f) * 0.8f;
            }
        loopW_ = (loopW_ + n) & (kLoopSize - 1);

        finish(raw, dry, x, outL, outR, n);
        pos_ += beatInc_ * n;
        shared.beats.fetch_add(1, std::memory_order_relaxed);
    }

    void bends(int n)
    {
        const double cell = std::floor(pos_ * 4.0);
        if (cell != skipCell_)                         // Skip: every 1/16 the position may slip
        {
            skipCell_ = cell;
            const float a = now_[kSkip] * 0.01f;
            static const double slip[6] = { -0.25, -0.5, -0.25, 0.25, -1.0, 0.5 };
            skip_ = a > 0.0f && rng_.uni() < 0.85f * a ? slip[rng_.next() % 6] : 0.0;
        }
        const float d = now_[kDrift] * 0.01f;
        for (Voice& v : v_)                            // Drift: every curve wanders off on its own
        {
            if (rng_.uni() < (float)n / (1.1f * fs_)) v.driftTo = rng_.bi();
            v.drift += (float)n / (0.8f * fs_) * (0.22f * d * v.driftTo - v.drift);
        }
    }

    void place(int s, float* const* x, float (*dry)[kChunk], float (*r)[kChunk], int n, bool want, bool bend, bool needDry)
    {
        Voice& v = v_[s];
        const int band = pick(s, fBand);
        const int type = s == kTime ? 0 : s == kPan ? pick(s, fD) : s == kDrive || s == kFilter ? pick(s, fA) : 0;
        if (v.gate <= 0.0f && v.awake) { v.awake = false; shared.live[s].store(false, std::memory_order_relaxed); }
        if (!v.awake)
        {
            if (!want) { if (s == kTime) for (int i = 0; i < n; ++i) record(x[0][i], x[1][i]); return; }
            wake(s); v.awake = true; v.band = band; v.type = type; v.dip = 1; v.mix = val(s, fMix) * 0.01f;
            shared.live[s].store(true, std::memory_order_relaxed);
        }
        const bool open = want && v.band == band;      // another band: close, change, open

        float part[2][kChunk], q[2][kChunk];
        const bool split = v.band > 0;
        if (split)
        {
            static const uint8_t mask[6] = { 7, 1, 2, 4, 3, 6 };
            const int m = mask[v.band];
            v.split.set(now_[kLowSplit], now_[kHighSplit], fs_);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i)
            {
                float b[3];
                v.split.run(c, x[c][i], b[0], b[1], b[2]);
                part[c][i] = (m & 1 ? b[0] : 0) + (m & 2 ? b[1] : 0) + (m & 4 ? b[2] : 0);
                r[c][i] = (m & 1 ? 0 : b[0]) + (m & 2 ? 0 : b[1]) + (m & 4 ? 0 : b[2]);
            }
        }
        else { std::memcpy(part[0], x[0], sizeof(float) * (size_t)n); std::memcpy(part[1], x[1], sizeof(float) * (size_t)n); }

        // the curve -> e[0] left, e[1] right
        float a[kChunk], e[2][kChunk], w[kChunk];
        const float ev = val(s, fEnv) * 0.01f;
        const bool follow = std::fabs(ev) > 0.001f;
        if (follow) envelope(s, part_(part), n, a);
        for (int i = 0; i < n; ++i) w[i] = follow ? (ev > 0 ? 1.0f - ev * (1.0f - a[i]) : 1.0f + ev * a[i]) : 1.0f;
        const float depthTo = val(s, fDepth) * now_[kDepthAll] * 0.0001f, dd = (depthTo - v.depth) / (float)n;
        const float leakAmt = bend ? now_[kLeak] * 0.01f : 0.0f;
        const float mixTo = val(s, fMix) * 0.01f, dm = (mixTo - v.mix) / (float)n;
        float* qp[2] = { q[0], q[1] };
        std::memcpy(q, part, sizeof q);

        if (s == kTime) timePart(v, part, q, n, bend, leakAmt, dd);
        else
        {
            // Below 50 Hz: 0.4 ms two-pole de-click. 50..500 Hz: 0.05 ms. Above 500 Hz: raw (Smooth rounds the table).
            const bool rawRate = v.hz >= 500.0;
            const float kd = rawRate ? 1.0f : (v.hz >= 50.0 || leakAmt > 0.0f ? fast_ : fine_);
            const double apart = s == kVolume ? (double)val(s, fE) * 0.005 : 0.0;
            for (int i = 0; i < n; ++i)
            {
                const float d = v.depth + dd * (float)(i + 1);
                const float lk = leakAmt > 0 ? leakAmt * 0.9f * (part[0][i] + part[1][i]) : 0.0f;
                const double ph = v.ph[i];
                const float y = height(s, ph, bend, lk);
                if (i == 0) { shared.phase[s].store((float)(ph < 0 ? 0.9999 : ph), std::memory_order_relaxed); shared.height[s].store(y, std::memory_order_relaxed); }
                if (s == kPan)
                {
                    const float p = clampf(val(s, fA) * 0.01f + (2.0f * y - 1.0f) * d * w[i], -1.0f, 1.0f);
                    e[0][i] = rawRate ? (v.d1[2] = v.d2[2] = p) : ease(v, 2, p, kd);
                    continue;
                }
                const float m = (d >= 0 ? 1.0f - d * (1.0f - y) : 1.0f + d * y) * w[i];
                e[0][i] = rawRate ? (v.d1[0] = v.d2[0] = m) : ease(v, 0, m, kd);
                if (apart > 0.0)
                {
                    const float z = height(s, ph < 0 ? ph : frac(ph + apart), bend, lk);
                    const float m1 = (d >= 0 ? 1.0f - d * (1.0f - z) : 1.0f + d * z) * w[i];
                    e[1][i] = rawRate ? (v.d1[1] = v.d2[1] = m1) : ease(v, 1, m1, kd);
                }
                else { e[1][i] = e[0][i]; v.d1[1] = v.d1[0]; v.d2[1] = v.d2[0]; }
            }
            effect(s, v, qp, e, n, v.hz > 250.0 || leakAmt > 0.0f);
        }
        v.depth = depthTo;

        // a new type: duck under for 3 ms rather than flash the untouched sound
        const bool dips = type != v.type;
        if (dips || v.dip < 1.0f)
            for (int i = 0; i < n; ++i)
            {
                v.dip = clampf(v.dip + (dips ? -dipInc_ : dipInc_), 0.0f, 1.0f);
                const float g = v.dip * v.dip * (3 - 2 * v.dip);
                q[0][i] *= g; q[1][i] *= g;
            }
        if (dips && v.dip <= 0.0f) { v.type = type; if (s == kFilter) filter_.clear(); if (s == kDrive) drive_.clear(); }

        // DRIVE blends inside (at four times the rate); TIME's blend also follows its envelope
        for (int i = 0; i < n; ++i)
        {
            v.gate = clampf(v.gate + (open ? gateInc_ : -gateInc_), 0.0f, 1.0f);
            const float m = s == kDrive ? 1.0f : (v.mix + dm * (float)(i + 1)) * (s == kTime ? w[i] : 1.0f);
            for (int c = 0; c < 2; ++c)
            {
                float d = part[c][i], rest = split ? r[c][i] : 0.0f;
                if (s == kTime) { const float z = d; d = v.dl[c][1]; v.dl[c][1] = v.dl[c][0]; v.dl[c][0] = z; }
                if (split && s == kTime) { const float z = rest; rest = restDl_[c][1]; restDl_[c][1] = restDl_[c][0]; restDl_[c][0] = z; }
                if (split && s == kDrive) rest = thruRest_.run(c, rest);
                const float y = rest + d + m * (q[c][i] - d);
                x[c][i] += v.gate * (y - x[c][i]);
                if (needDry)                           // the untouched sound takes the same turns
                {
                    float o = dry[c][i];
                    if (split)
                    {
                        const Svf::Out p1 = v.ap1.run(c, o, v.split.g1, Split::K); o = p1.lp - Split::K * p1.bp + p1.hp;
                        const Svf::Out p2 = v.ap2.run(c, o, v.split.g2, Split::K); o = p2.lp - Split::K * p2.bp + p2.hp;
                    }
                    if (s == kTime) { const float z = o; o = d2_[c][1]; d2_[c][1] = d2_[c][0]; d2_[c][0] = z; }
                    if (s == kDrive) o = thruDry_.run(c, o);
                    dry[c][i] += v.gate * (o - dry[c][i]);
                }
            }
        }
        v.mix = mixTo;
        if (v.gate <= 0.0f && v.band != band) { v.band = band; v.split.clear(); v.ap1.clear(); v.ap2.clear(); }
    }
    const float* const* part_(float (*p)[kChunk]) { pp_[0] = p[0]; pp_[1] = p[1]; return pp_; }

    static float ease(Voice& v, int j, float x, float k) { v.d1[j] += k * (x - v.d1[j]); v.d2[j] += k * (v.d1[j] - v.d2[j]); return v.d2[j]; }

    void record(float l, float r) { time_.write(l, r); }

    void timePart(Voice& v, float (*part)[kChunk], float (*q)[kChunk], int n, bool bend, float leak, float dd)
    {
        const int range = pick(kTime, fA);
        const double span = range == 0 ? v.cyc : (range == 1 ? 0.020 : range == 2 ? 0.010 : 0.0025) * fs_;
        const float sm = set_.v[P(kTime, fSmooth)] * 0.01f, wow = val(kTime, fB) * 0.01f, tone = val(kTime, fC) * 0.01f;
        const double lag = (double)val(kTime, fD) * 0.01 * 0.125;
        const float fb = val(kTime, fE) * 0.01f;
        const float maxFadeSec = (float)(0.25 * v.cyc / (double)fs_);
        const float fadeSec = std::min(0.001f + 0.040f * sm * sm, std::max(0.0001f, maxFadeSec));
        time_.fadeInc = 1.0f / std::max(1.0f, fadeSec * fs_);
        const double jumpThr = v.hz >= 750.0 ? 1e9 : (v.hz > 40.0 ? std::max(6.0, 3.5 * span * (v.hz / (double)fs_)) : 6.0);
        const float at = std::fabs(tone), tk = poleK(tone < 0 ? 16000.0f * fastExp2(-5.2f * at) : 20.0f * fastExp2(6.2f * at), fs_);
        for (int i = 0; i < n; ++i)
        {
            float f[2] = { 0, 0 };
            if (fb > 0.0f) for (int c = 0; c < 2; ++c) f[c] = fb * back_[c];
            record(part[0][i] + f[0], part[1][i] + f[1]);
            wow_[0] += 0.73f / fs_; wow_[1] += 6.1f / fs_; for (float& w : wow_) if (w >= 1.0f) w -= 1.0f;
            const double w0 = wow > 0.0f ? (double)(wow * wow * fs_ * (0.0042f * (1.0f + sinp(2.0f * wow_[0])) + 0.00016f * (1.0f + sinp(2.0f * wow_[1])))) : 0.0;
            double used = 0;
            for (int c = 0; c < 2; ++c)
            {
                double ph = v.ph[i], y = 1.0;
                if (ph >= 0.0)
                {
                    if (c == 1 && lag > 0.0) ph = frac(ph + 1.0 - lag);
                    if (bend && (int)(set_.v[kPatch] + 0.5f) == 1) ph = 0.999999 - ph;
                    hint_[c] = v.curve.find(ph, hint_[c]);
                    y = v.curve.n ? Curve::at(v.curve.s[hint_[c]], ph) : 1.0;
                    if (bend)
                    {
                        const float cross = now_[kCross] * 0.01f;
                        if (cross > 0.0f && v_[kDrive].ph[0] >= 0) y += (double)cross * ((double)v_[kDrive].table.at(v_[kDrive].ph[0]) - y);
                        if ((int)(set_.v[kPatch] + 0.5f) == 2) y = 1.0 - y;
                        if (now_[kStep] > 0.0f) y = (double)stepped((float)y);
                    }
                }
                const double depth = (double)(v.depth + dd * (float)(i + 1));    // how far back the bottom of the picture is
                double off = ph < 0.0 ? 0.0 : depth >= 0 ? (1.0 - y) * depth * span : y * -depth * span;
                if (leak > 0.0f) off += (double)(leak * 0.0016f * fs_ * (1.0f + sat(2.0f * part[c][i])));
                if (i == 0 && c == 0) { shared.phase[kTime].store((float)(v.ph[0] < 0 ? 0.9999 : v.ph[0]), std::memory_order_relaxed); shared.height[kTime].store((float)y, std::memory_order_relaxed); }
                off += w0;
                used = off;
                float o = time_.play(c, off + TimeFx::kMin, jumpThr);
                if (at > 0.002f) { const float l = time_.t1.lp(c, o, tk), l2 = time_.t2.lp(c, tone < 0 ? l : o - l, tk); o = tone < 0 ? l2 : o - l; }
                q[c][i] = o;
            }
            if (fb > 0.0f)                             // only what comes from the past goes back in: 'now' would whistle
            {
                const float g = clampf((float)used / (0.012f * fs_), 0.0f, 1.0f);
                for (int c = 0; c < 2; ++c) back_[c] = sat(q[c][i] * 1.05f) * g;
            }
            else back_[0] = back_[1] = 0.0f;
        }
    }

    void effect(int s, Voice& v, float* const* q, float (*e)[kChunk], int n, bool audioRate)
    {
        const float A = val(s, fA), B = val(s, fB), C = val(s, fC), D = val(s, fD), E = val(s, fE);
        switch (s)
        {
            case kDrive: drive_.run(q, e[0], n, fs_, v.type, B, C * 0.01f, D * 0.01f, E * 0.01f, val(s, fMix) * 0.01f, audioRate); break;
            case kNoise:
            {
                const float g = B * 0.01f, lv = g * g * 1.9f * noiseRef_;
                for (int i = 0; i < n; ++i) e[0][i] *= lv;
                noise_.run(q, e[0], n, fs_, pick(s, fA), C, D, E * 0.01f);
                break;
            }
            case kFilter: filter_.run(q, e[0], n, fs_, v.type, B, C * 0.01f, D / 24.0f, E * 0.01f, audioRate); break;
            case kCrush: crush_.run(q, e[0], n, fs_, A, B, C * 0.01f, pick(s, fD), E * 0.01f, audioRate); break;
            case kVolume:
            {
                if (B > 0.05f || std::fabs(C) > 0.05f || std::fabs(D) > 0.05f) volume_.dynamics(q, n, fs_, B * 0.01f, C * 0.01f, D * 0.01f);
                const float g = dbToGain(A), dg = (g - trim_[0]) / (float)n;
                for (int i = 0; i < n; ++i)
                {
                    const float t = trim_[0] + dg * (float)(i + 1);
                    for (int c = 0; c < 2; ++c) { const float y = e[c][i]; q[c][i] *= t * y * (0.5f + 0.5f * y); }
                }
                trim_[0] = g;
                break;
            }
            case kPan: pan_.run(q, e[0], n, fs_, B * 0.01f, C, v.type, 1.0f); ramp(q, n, trim_[1], dbToGain(E)); break;
            default:
            {
                const float w = A * 0.01f, dw = (w - width0_) / (float)n;
                for (int i = 0; i < n; ++i) e[0][i] *= width0_ + dw * (float)(i + 1);
                width0_ = w;
                width_.run(q, e[0], n, fs_, 1.0f, B, C * 0.01f, 1.0f, E * 0.01f);
                ramp(q, n, trim_[2], dbToGain(D));
                break;
            }
        }
    }
    static void ramp(float* const* q, int n, float& g, float to)
    {
        const float d = (to - g) / (float)n;
        for (int i = 0; i < n; ++i) { const float t = g + d * (float)(i + 1); q[0][i] *= t; q[1][i] *= t; }
        g = to;
    }

    void finish(float (*raw)[kChunk], float (*dry)[kChunk], float (*x)[kChunk], float* outL, float* outR, int n)
    {
        const float mt = now_[kMixAll] * 0.01f, dm = (mt - mixAll_) / (float)n;
        const float ot = dbToGain(now_[kOutput]), dq = (ot - out_) / (float)n, dg = (guardT_ - guard_) * (1.0f - std::exp(-(float)n / (0.05f * fs_))) / (float)n;
        const float eng = set_.v[kEngage] >= 0.5f ? 1.0f : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            mixAll_ += dm; out_ += dq; guard_ += dg;
            engage_ = clampf(engage_ + (eng > 0.5f ? gateInc_ : -gateInc_), 0.0f, 1.0f);
            float y[2];
            for (int c = 0; c < 2; ++c)
            {
                const float a = raw[c][i], b = dry[c][i] + mixAll_ * (x[c][i] - dry[c][i]);
                klp_[0][c] += kLp_ * (a - klp_[0][c]); klp_[1][c] += kLp_ * (b - klp_[1][c]);
                const float ka = a + 0.58f * (a - klp_[0][c]), kb = clampf(b + 0.58f * (b - klp_[1][c]), -4.0f, 4.0f);
                eIn_ += ka * ka; eOut_ += kb * kb;
                y[c] = b * guard_ * out_;
            }
            lim_ += limRel_ * (1.0f - lim_);
            const float p = std::max(std::fabs(y[0]), std::fabs(y[1]));
            if (p * lim_ > kCeil) lim_ = kCeil / p;
            outL[i] = raw[0][i] + engage_ * (y[0] * lim_ - raw[0][i]);
            outR[i] = raw[1][i] + engage_ * (y[1] * lim_ - raw[1][i]);
        }
        eN_ += n;
        if (eN_ < 1024) return;
        // Level: compares loudness before and after over about two seconds and only ever turns down
        const double sec = (double)eN_ / fs_, a = eIn_ / eN_, b = eOut_ / eN_;
        eIn_ = eOut_ = 0; eN_ = 0;
        if (a > 1e-7)
        {
            seen_ = std::min(seen_ + sec, 2.0);
            const double kk = std::min(1.0, sec / std::max(seen_, sec));
            pIn_ += kk * (a - pIn_); pOut_ += kk * (b - pOut_);
            const float over = pOut_ > 1e-12 ? (float)std::sqrt(pIn_ * 1.12 / pOut_) : 1.0f;
            const float trust = (float)std::min(1.0, seen_ * 4.0);
            guardT_ = set_.v[kLevel] >= 0.5f ? 1.0f + trust * (clampf(over, 0.06f, 1.0f) - 1.0f) : 1.0f;
        }
        else if (set_.v[kLevel] < 0.5f) guardT_ = 1.0f;
    }

    static constexpr float kCeil = 0.95f;
    static constexpr int kLoopSize = 2048;

    float fs_ = 48000, gateInc_ = 0.003f, dipInc_ = 0.007f, fine_ = 0.05f, fast_ = 0.3f, kLp_ = 0.2f, limRel_ = 0.0002f, sm_ = 0.05f, dcK_ = 0.003f;
    float hitFast_ = 0.03f, hitFall_ = 0.001f, hitSlow_ = 0.0007f;
    Settings set_{};
    float now_[kNumSound] = {};
    bool first_ = true, synced_ = false, live_[kNumShapers] = {};
    int order_[kNumShapers] = { 0, 1, 2, 3, 4, 5, 6, 7 }, want_[kNumShapers] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    Voice v_[kNumShapers];
    int nextCurve_ = 0, hint_[2] = {};
    double pos_ = 0, beatInc_ = 0, bar_ = 4, skip_ = 0, skipCell_ = -1;
    float hF_ = 0, hS_ = 0, noiseRef_ = 0.1f;
    int hitWait_ = 0, clearing_ = 0;
    Rng rng_;

    TimeFx time_; DriveFx drive_; NoiseFx noise_; FilterFx filter_; CrushFx crush_; VolumeFx volume_; PanFx pan_; WidthFx width_;
    Through thruRest_, thruDry_;
    float wow_[2] = {}, back_[2] = {}, restDl_[2][2] = {}, d2_[2][2] = {}, trim_[3] = { 1, 1, 1 }, width0_ = 1;
    const float* pp_[2] = {};

    float loop_[2][kLoopSize] = {}; int loopW_ = 0, loopLen_ = 293; OnePole loopDc_;
    float mixAll_ = 1, out_ = 1, engage_ = 1, guard_ = 1, guardT_ = 1, lim_ = 1, klp_[2][2] = {};
    double eIn_ = 0, eOut_ = 0, pIn_ = 0, pOut_ = 0, seen_ = 0;
    int eN_ = 0;
};

}  // namespace cvz
