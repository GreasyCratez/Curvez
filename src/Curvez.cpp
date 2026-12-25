// Curvez.cpp - Curvez: eight effects in a row, each one moved by a curve. Insert effect for standalone MPCs.
//
// SPDX-License-Identifier: MIT
//
// The sound is in cvz_engine.h (clock, chain) and cvz_dsp.h (the eight effects); cvz_curves.h holds the curves,
// cvz_params.h the parameter list, cvz_programs.h the programs. This file feeds the engine, formats the values, and runs
// the screen: drawing with a finger, swapping two places of the chain, the curve pictures and the playheads.
//
// Threads: process() runs the engine and shares only relaxed atomics with the screen thread. The screen thread (started
// by the entry point once the object is complete, stopped on effClose) looks at the pens and swap keys every 20 ms and
// announces pictures 12 times a second, at most kPerTick values each time and nothing while no sound runs.
// prepare() / reset() may arrive on another thread while process() runs, so they only raise a flag.
// MIDI: the MPC gives effects none.

#include "mpc_plugin.h"
#include "gc_preset_report.h"   // the MPC's knobs follow a preset pick
#include "cvz_engine.h"
#include "cvz_programs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace cvz;

class Curvez : public mpc::Plugin
{
public:
    Curvez() : mpc::Plugin(makeInfo())
    {
        std::vector<float> d((size_t)kNumParams);
        defaults(d.data());
        for (int i = 0; i < kNumParams; ++i) addParam(makeParam(i, d[(size_t)i]));
        if (numParams() != kNumParams) mpc::log("Curvez: parameter count mismatch");
        for (const Prog& p : programs())
        {
            valuesOf(p, d.data());
            addProgram(p.name, d);
        }
        valuesOf(programs()[0], d.data());
        for (int i = kCol0; i < kNumParams; ++i) set(i, d[(size_t)i]);
        resync();
    }
    ~Curvez() override { stopScreen(); }

    void startScreen()
    {
#if !defined(__wasm__)
        if (!screen_.joinable()) screen_ = std::thread([this] { screenLoop(); });
#endif
    }
    void stopScreen()
    {
        { std::lock_guard<std::mutex> lk(mutex_); stop_.store(true); }
        wake_.notify_all();
        if (screen_.joinable()) screen_.join();
    }
    void loading() { loads_.fetch_add(1, std::memory_order_acq_rel); }          // odd = a program or state is being written

    void touch(int index, float v)                                              // any thread: the host moved a pen
    {
        if (index < kPenX0 || index >= kBent0) return;
        const uint32_t n = head_.fetch_add(1, std::memory_order_acq_rel);
        ring_[n & 255u].store(((n + 1u) & 0xffffu) << 16 | (uint32_t)(index - kPenX0) << 12 | (uint32_t)penStep12(v), std::memory_order_release);
    }

    void prepare(double sampleRate, int) override { pendingFs_.store(sampleRate > 1000.0 ? sampleRate : 44100.0, std::memory_order_release); }
    void reset() override { resetPending_.store(true, std::memory_order_release); }

    void process(mpc::ProcessContext& ctx) override
    {
        mpc::ScopedDenormalsOff noDenormals;
        const double fs = pendingFs_.exchange(0.0, std::memory_order_acq_rel);
        if (fs > 0.0) { engine_->prepare((float)fs); resetPending_.store(false, std::memory_order_relaxed); }
        if (resetPending_.exchange(false, std::memory_order_acq_rel)) engine_->reset();
        if (ctx.numInputs < 1 || ctx.numOutputs < 1) return;
        Settings s;
        for (int i = 0; i < kNumSound; ++i) s.v[i] = get(i);
        engine_->set(s);
        Clock ck;
        const mpc::Transport& t = ctx.transport;
        if (t.valid)
        {
            if (t.tempoValid) ck.bpm = t.bpm;
            ck.playing = t.playing && t.ppqValid;
            ck.beat = t.ppqPos;
            if (t.timeSigDenominator > 0 && t.timeSigNumerator > 0) ck.beatsPerBar = 4.0 * t.timeSigNumerator / t.timeSigDenominator;
        }
        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : inL;
        float* outL = ctx.outputs[0];
        if (ctx.numOutputs > 1) { engine_->process(inL, inR, outL, ctx.outputs[1], ctx.numFrames, ck); listen(outL, ctx.outputs[1], ctx.numFrames, ctx.sampleRate); return; }
        for (int pos = 0; pos < ctx.numFrames; pos += kScratch)
        {
            const int m = std::min(kScratch, ctx.numFrames - pos);
            engine_->process(inL + pos, inR + pos, outL + pos, scratch_, m, ck);
            ck.beat += m / ctx.sampleRate * ck.bpm / 60.0;
        }
        listen(outL, outL, ctx.numFrames, ctx.sampleRate);
    }

    // The drawn curves travel with the project: 'C' 1, then 8 x 64 heights in 16 bits.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.push_back('C'); out.push_back(1);
        for (auto& shaper : engine_->shared.point) for (auto& p : shaper)
        {
            const int v = (int)std::lround((double)clampf(p.load(std::memory_order_relaxed), 0.0f, 1.0f) * 65280.0);    // 255 x 256: every 1/16 is exact
            out.push_back((uint8_t)(v & 255)); out.push_back((uint8_t)(v >> 8));
        }
    }
    void loadExtraState(const uint8_t* d, size_t n) override
    {
        if (d == nullptr || n < 2 + 2 * (size_t)kNumShapers * kPoints || d[0] != 'C' || d[1] != 1) return;
        d += 2;
        for (int s = 0; s < kNumShapers; ++s)
        {
            for (int i = 0; i < kPoints; ++i, d += 2)
                engine_->shared.point[s][i].store(std::min(1.0f, (float)(d[0] | d[1] << 8) / 65280.0f), std::memory_order_relaxed);
            engine_->shared.version[s].fetch_add(1, std::memory_order_release);
        }
    }

    bool formatValue(int index, float v, std::string& out) override
    {
        if (index >= kNumSound || (index >= kPenX0 && index < kBent0) || (index >= kSwap0 && index < kPen)) { out.clear(); return true; }
        if (index >= kSlot0 && index < kBent0) return false;
        const int f = index >= kNumGlobal && index < kSlot0 ? (index - kNumGlobal) % kNumFields : -1;
        const int s = f >= 0 ? (index - kNumGlobal) / kNumFields : -1;
        const Def d = defOf(index);
        char b[32];
        const int r = (int)std::lround(v);
        if (s == kPan && f == fA)                       // Center
        {
            if (r == 0) { out = "C"; return true; }
            std::snprintf(b, sizeof b, "%s%d", r < 0 ? "L" : "R", std::abs(r)); out = b; return true;
        }
        if (f == fShift || (s == kVolume && f == fE))
            { std::snprintf(b, sizeof b, "%d deg", (int)std::lround(v * (f == fShift ? 3.6f : 1.8f))); out = b; return true; }
        switch (d.kind)
        {
            case kdPct: std::snprintf(b, sizeof b, "%d %%", r); break;
            case kdBi: std::snprintf(b, sizeof b, r == 0 ? "%d %%" : "%+d %%", r); break;
            case kdDb: if (std::fabs(v) < 0.05f) { out = "0 dB"; return true; } std::snprintf(b, sizeof b, d.lo < 0 ? "%+.1f dB" : "%.1f dB", (double)v); break;
            case kdMs: std::snprintf(b, sizeof b, v < 9.95f ? "%.1f ms" : "%.0f ms", (double)v); break;
            case kdHzOff: if (v < 21.0f) { out = "Off"; return true; } [[fallthrough]];
            case kdHz: if (v < 999.5f) std::snprintf(b, sizeof b, "%d Hz", r); else std::snprintf(b, sizeof b, "%.1f kHz", (double)v * 0.001); break;
            case kdSt: if (std::fabs(v) < 0.05f) { out = "0 st"; return true; } std::snprintf(b, sizeof b, "%+.1f st", (double)v); break;
            case kdBits: std::snprintf(b, sizeof b, "%.1f bit", (double)v); break;
            default: return false;
        }
        out = b;
        return true;
    }

    void screenTick(bool heads)                         // public for the tests
    {
        const uint32_t load = loads_.load(std::memory_order_acquire);
        if (load & 1u) return;
        if (load != seenLoad_) { resync(); seenLoad_ = load; return; }
        pens(load);
        swaps(load);
        paint(heads);
    }

private:
    static int penStep12(float v) { return (int)std::lround(clampf(v, 0.0f, 1.0f) * 4095.0f); }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Curvez";
        i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('C', 'r', 'v', 'z');    // == "uid" in plugin.json
        i.version = 2010;                               // 0.2.1 = X*10000 + Y*1000 + Z*10
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.sendsMidi = false;
        i.wantsMidi = false;
        i.tailSamples = 0;
        return i;
    }

    static mpc::Param fromDef(const Def& d, const std::string& id, const std::string& name, float def)
    {
        using namespace mpc;
        switch (d.kind)
        {
            case kdSwitch: return boolParam(id.c_str(), name.c_str(), def >= 0.5f);
            case kdChoice: return choiceParam(id.c_str(), name.c_str(), std::vector<std::string>(d.names, d.names + d.count), (int)def);
            case kdHz: case kdHzOff: case kdMs: return logParam(id.c_str(), name.c_str(), d.lo, d.hi, def, "", 1);
            case kdDb: case kdSt: case kdBits: return floatParam(id.c_str(), name.c_str(), d.lo, d.hi, def, "", 1);
            default: return floatParam(id.c_str(), name.c_str(), d.lo, d.hi, def, "", 0);
        }
    }

    static mpc::Param makeParam(int i, float def)
    {
        using namespace mpc;
        char id[32], name[40];
        if (i < kNumGlobal || (i >= kBent0 && i < kNumSound)) return fromDef(defOf(i), defOf(i).id, defOf(i).name, def);
        if (i < kSlot0)
        {
            static const char* const lower[kNumShapers] = { "time", "drive", "noise", "filter", "crush", "volume", "pan", "width" };
            const int s = (i - kNumGlobal) / kNumFields, f = (i - kNumGlobal) % kNumFields;
            Def d = defOf(i);
            const char* lengths[kNumLengths];
            for (int k = 0; k < kNumLengths; ++k) lengths[k] = kLengths[k].name;
            if (f == fCurve) { d.names = s == kTime ? kTimeNames : kShapeNames; d.count = s == kTime ? kNumTimes : kNumShapes; }
            if (f == fLength) { d.names = lengths; d.count = kNumLengths; }
            std::snprintf(id, sizeof id, "%s_%s", lower[s], d.id);
            std::snprintf(name, sizeof name, "%s %s", kShaperNames[s], d.name);
            return fromDef(d, id, name, def);
        }
        auto pic = [&](float x) { Param p = floatParam(id, name, 0.0f, 1.0f, x, "", 4); p.automatable = false; return p; };
        if (i < kSwap0)
        {
            std::snprintf(id, sizeof id, "slot%d", i - kSlot0 + 1); std::snprintf(name, sizeof name, "Place %d", i - kSlot0 + 1);
            return choiceParam(id, name, std::vector<std::string>(kShaperNames, kShaperNames + kNumShapers), (int)def);
        }
        if (i < kPen)
        {
            std::snprintf(id, sizeof id, "swap%d", i - kSwap0 + 1); std::snprintf(name, sizeof name, "Swap %d-%d", i - kSwap0 + 1, i - kSwap0 + 2);
            Param p = boolParam(id, name, false); p.automatable = false; return p;
        }
        if (i == kPen) { Param p = choiceParam("pen", "Pen", std::vector<std::string>(kPenNames, kPenNames + kNumPens), 0); p.automatable = false; return p; }
        if (i < kCol0)
        {
            const bool pen = i < kBent0;
            const int k = i - (pen ? (int)kPenX0 : (int)kPhase0);
            std::snprintf(id, sizeof id, "%s%d%c", pen ? "pen" : "d_head", k / 2 + 1, k % 2 ? 'y' : 'x');
            std::snprintf(name, sizeof name, "%s %s %c", kShaperNames[k / 2], pen ? "Pen" : "Head", k % 2 ? 'Y' : 'X');
            return pic(def);
        }
        const int k = i - kCol0;
        std::snprintf(id, sizeof id, "d_c%d_%02d", k / kPoints + 1, k % kPoints); std::snprintf(name, sizeof name, "%s Bar %d", kShaperNames[k / kPoints], k % kPoints + 1);
        return pic(def);
    }

    // ---- screen thread ------------------------------------------------------------------------------------------------
    static constexpr int kPerTick = 12;                 // every 20 ms: at most 600 a second, never in a burst (a flood makes
                                                        // the MPC's screen lag); the playheads add up to 200 a second

    void listen(const float* a, const float* b, int n, double fs)      // audio thread: is anything sounding?
    {
        float p = 0.0f;
        for (int i = 0; i < n; ++i) p = std::max(p, std::max(std::fabs(a[i]), std::fabs(b[i])));
        quiet_ = p > 1e-5f ? 0.0f : std::min(quiet_ + (float)(n / fs), 10.0f);
        heard_.store(quiet_ < 1.0f, std::memory_order_relaxed);
    }

    void screenLoop()
    {
        std::unique_lock<std::mutex> lk(mutex_);
        int k = 0;
        while (!stop_.load())
        {
            wake_.wait_for(lk, std::chrono::milliseconds(20), [this] { return stop_.load(); });
            if (!stop_.load()) screenTick((++k & 3) == 0);
        }
    }

    void resync()                                       // after a program or a project: take everything as it stands
    {
        for (int s = 0; s < kNumShapers; ++s)
        {
            for (int a = 0; a < 2; ++a) pen_[s][a] = penStep12(getNormalised(kPenX0 + 2 * s + a));
            idle_[s] = 1000; last_[s] = -1; half_[s] = 0; waited_[s] = false; picIx_[s] = -1;
        }
        for (int i = 0; i < kNumShapers - 1; ++i) swap_[i] = get(kSwap0 + i) >= 0.5f;
        tail_ = head_.load(std::memory_order_acquire);
    }

    void say(int p, float norm) { if (getNormalised(p) != norm) { setNormalised(p, norm); notifyHostParameterChanged(p); } }

    void swaps(uint32_t load)
    {
        for (int i = 0; i < kNumShapers - 1; ++i)
        {
            const bool now = get(kSwap0 + i) >= 0.5f;
            if (now == swap_[i]) continue;
            if (loads_.load(std::memory_order_acquire) != load) return;
            swap_[i] = now;                             // a tap flips the key: either way round it means "swap"
            float v[kNumShapers]; int o[kNumShapers];
            for (int k = 0; k < kNumShapers; ++k) v[k] = get(kSlot0 + k);
            orderOf(v, o);                              // also mends an order that automation has broken
            std::swap(o[i], o[i + 1]);
            for (int k = 0; k < kNumShapers; ++k) say(kSlot0 + k, (float)o[k] / (float)(kNumShapers - 1));
        }
    }

    // A finger on a curve window. Every movement the host sends is noted as it comes (touch()), so a fast stroke keeps its
    // beginning. The pad reports x and y one after the other: the two are taken together, and half a pair waits one look
    // for the other half. It says nothing when the finger lifts: a stroke starts after 160 ms of rest.
    void pens(uint32_t load)
    {
        bool had[kNumShapers] = {};
        while (true)
        {
            const uint32_t e = ring_[tail_ & 255u].load(std::memory_order_acquire);
            if ((e >> 16) != ((tail_ + 1u) & 0xffffu))
            {
                const uint32_t head = head_.load(std::memory_order_acquire);
                if (head - tail_ > 256u) { tail_ = head; continue; }         // fell behind: go on from here
                break;
            }
            if (loads_.load(std::memory_order_acquire) != load) return;
            ++tail_;
            const int s = (int)((e >> 12) & 15u) / 2, axis = (int)((e >> 12) & 1u);
            const int v = (int)(e & 4095u);
            if (v == pen_[s][axis]) continue;                                // the host repeating itself is not a finger
            if (half_[s] == 1 << axis) point(s);                             // the same half again: the other one stood still
            pen_[s][axis] = v;
            half_[s] |= 1 << axis;
            had[s] = true;
            if (half_[s] == 3) point(s);
        }
        for (int s = 0; s < kNumShapers; ++s)
        {
            if (had[s]) { waited_[s] = false; continue; }
            if (half_[s] != 0) { if (waited_[s]) point(s); waited_[s] = !waited_[s]; }
            else if (idle_[s] < 1000) ++idle_[s];
        }
    }

    void point(int s)
    {
        half_[s] = 0;
        if (idle_[s] >= 8) last_[s] = -1;
        idle_[s] = 0;
        draw(s, (float)pen_[s][0] / 4095.0f, (float)pen_[s][1] / 4095.0f);
    }

    void draw(int s, float x, float y)
    {
        Shared& sh = engine_->shared;
        float p[kPoints];
        const int ix = (int)get(P(s, fCurve));
        if (ix == 0) for (int i = 0; i < kPoints; ++i) p[i] = sh.point[s][i].load(std::memory_order_relaxed);
        else                                            // the first touch takes a copy of the factory curve
        {
            buildCurve(*curve_, s, ix, nullptr);
            table_->build(*curve_, 0.0f);
            for (int i = 0; i < kPoints; ++i) { const double c = (i + 0.5) / kPoints; p[i] = s == kTime ? (float)curve_->eval(c) : table_->at(c); }
        }
        const int at = std::clamp((int)(x * kPoints), 0, kPoints - 1), pen = (int)get(kPen);
        const bool time = s == kTime;
        if (pen == penClear) { for (float& q : p) q = 1.0f; }
        else if (pen == penFree)
        {
            const int from = last_[s] < 0 ? at : last_[s], d = at >= from ? 1 : -1;
            const float y0 = last_[s] < 0 ? y : lastY_[s];
            for (int i = from;; i += d) { const float t = at == from ? 1.0f : (float)(i - from) / (float)(at - from); p[i] = y0 + t * (y - y0); if (i == at) break; }
            last_[s] = at; lastY_[s] = y;
        }
        else                                            // whole cells: 16 steps, or 8 ramps and arcs
        {
            const int w = pen == penStep ? 4 : 8, a = at / w * w;
            const float top = time ? std::round(y * 16.0f) / 16.0f : y, full = (float)w / kPoints;
            for (int i = 0; i < w; ++i)
            {
                const float t = ((float)i + 0.5f) / (float)w;
                float v = top;                          // on TIME the ramps are speeds: half speed, double speed, a scratch
                if (pen == penFall) v = time ? top - 0.5f * full * t : top * (1.0f - t);
                else if (pen == penRise) v = time ? top - full * (1.0f - t) : top * t;
                else if (pen == penArc) v = time ? top - 0.5f * full * std::sin(kPi * t) : top * std::sin(kPi * t);
                p[a + i] = v;
            }
        }
        for (int i = 0; i < kPoints; ++i) sh.point[s][i].store(clampf(p[i], 0.0f, 1.0f), std::memory_order_relaxed);
        sh.version[s].fetch_add(1, std::memory_order_release);
        if (ix != 0) say(P(s, fCurve), 0.0f);
    }

    void paint(bool heads)
    {
        Shared& sh = engine_->shared;
        int left = kPerTick;
        for (int k = 0; k < kNumShapers; ++k)           // the pictures of curves that changed
        {
            const int s = (paintNext_ + k) % kNumShapers;
            const int ix = (int)get(P(s, fCurve));
            const float sm = get(P(s, fSmooth)) * 0.01f;
            const uint32_t ver = sh.version[s].load(std::memory_order_acquire);
            const bool once = (int)get(P(s, fRun)) == 1;
            if (ix == picIx_[s] && sm == picSm_[s] && once == picOnce_[s] && (ix != 0 || ver == picVer_[s])) continue;
            float p[kPoints], c[kPoints];
            for (int i = 0; i < kPoints; ++i) p[i] = sh.point[s][i].load(std::memory_order_relaxed);
            buildCurve(*curve_, s, ix, p);
            table_->build(*curve_, s == kTime ? 0.0f : sm, once);
            columnsOf(*curve_, *table_, s, c);
            for (int i = 0; i < kPoints; ++i)
            {
                const int q = kCol0 + s * kPoints + i;
                if (std::fabs(getNormalised(q) - c[i]) < 1e-5f) continue;
                if (left <= 0) { paintNext_ = s; return; }          // the rest of it next time
                say(q, c[i]); --left;
            }
            picIx_[s] = ix; picOnce_[s] = once; picSm_[s] = sm; picVer_[s] = ver;
        }
        const uint32_t beat = sh.beats.load(std::memory_order_relaxed);
        if (!heads || beat == beatSeen_ || !heard_.load(std::memory_order_relaxed)) return;      // silence: nothing moves
        beatSeen_ = beat;
        for (int s = 0; s < kNumShapers; ++s)
        {
            if (!sh.live[s].load(std::memory_order_relaxed)) continue;
            say(kPhase0 + 2 * s, std::round(clampf(sh.phase[s].load(std::memory_order_relaxed), 0.0f, 1.0f) * 400.0f) / 400.0f);
            say(kPhase0 + 2 * s + 1, std::round(clampf(sh.height[s].load(std::memory_order_relaxed), 0.0f, 1.0f) * 200.0f) / 200.0f);
        }
    }

    static constexpr int kScratch = 1024;
    std::unique_ptr<Engine> engine_ = std::make_unique<Engine>();
    std::atomic<double> pendingFs_{ 44100.0 };
    std::atomic<bool> resetPending_{ false };
    std::atomic<uint32_t> loads_{ 0 };
    std::atomic<bool> heard_{ false };
    std::atomic<uint32_t> head_{ 0 }, ring_[256] = {};  // pen movements: number 16 bits, pen 4 bits, value 12 bits
    float quiet_ = 10.0f;                               // seconds of silence so far (audio thread)
    float scratch_[kScratch] = {};

    // screen thread only
    std::unique_ptr<Curve> curve_ = std::make_unique<Curve>();
    std::unique_ptr<Table> table_ = std::make_unique<Table>();
    int pen_[kNumShapers][2] = {}, half_[kNumShapers] = {};
    uint32_t tail_ = 0;
    float lastY_[kNumShapers] = {}, picSm_[kNumShapers] = {};
    int idle_[kNumShapers], last_[kNumShapers], picIx_[kNumShapers], paintNext_ = 0;
    uint32_t picVer_[kNumShapers] = {}, seenLoad_ = 0, beatSeen_ = 0;
    bool waited_[kNumShapers] = {}, picOnce_[kNumShapers] = {}, swap_[kNumShapers - 1];
    std::thread screen_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::atomic<bool> stop_{ false };
};

// Entry: GC_PLUGIN_ENTRY's (gc_preset_report.h), plus the screen thread, which must not take a program or a project that is
// being written for taps and pen strokes.
namespace {
VstIntPtr curvezDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    Curvez* c = e != nullptr && e->object != nullptr ? static_cast<Curvez*>(static_cast<mpc::Plugin*>(e->object)) : nullptr;
    if (c != nullptr && opcode == effClose) c->stopScreen();
    const bool load = c != nullptr && (opcode == effSetProgram || opcode == effSetChunk);
    if (load) c->loading();
    const VstIntPtr r = gc::PresetReporting<Curvez>::dispatcher(e, opcode, index, value, ptr, opt);
    if (load) c->loading();
    return r;
}

decltype(AEffect::setParameter) frameworkSet = nullptr;   // the same function for every instance

void curvezSet(AEffect* e, VstInt32 index, float v)
{
    frameworkSet(e, index, v);
    if (e != nullptr && e->object != nullptr) static_cast<Curvez*>(static_cast<mpc::Plugin*>(e->object))->touch((int)index, v);
}
}  // namespace

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    AEffect* e = gc::PresetReporting<Curvez>::create(host);
    if (e == nullptr) return nullptr;
    e->dispatcher = &curvezDispatcher;
    if (e->setParameter != &curvezSet) { frameworkSet = e->setParameter; e->setParameter = &curvezSet; }
    if (e->object != nullptr) static_cast<Curvez*>(static_cast<mpc::Plugin*>(e->object))->startScreen();
    return e;
}
#if defined(__APPLE__)
extern "C" MPC_EXPORT AEffect* main_macho(audioMasterCallback host) { return VSTPluginMain(host); }
#endif
