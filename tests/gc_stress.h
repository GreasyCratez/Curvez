// gc_stress.h - a black-box stress test for one GreasyCratez MPC plugin, driven through its VST2 entry point the
// way the MPC's host drives it. Every plugin carries an identical copy in tests/; tests/stress_test.cpp includes the
// plugin's .cpp, then this, and calls gc::stress::run(). Built and run by tools/run_tests.py (optional argument:
// seconds of parameter storm, default 10).
//
// What it does, all seeded and repeatable:
//   1. every factory program, at 44.1 / 48 / 96 kHz: noise, sine and silence in, every output sample finite and
//      under +48 dBFS (a warning above +24 dBFS);
//   2. parameter storm: every parameter jumps to a random value between blocks of random size (1 .. max block),
//      with hostile input (full-scale noise, DC, +12 dB square, clicks, denormal-level hiss); inputs both in-place
//      (the MPC's way) and in separate buffers;
//   3. all parameters at 0 and all at 1, out-of-range setParameter values (-1, 2) from a careless host;
//   4. MIDI storm (notes, CCs, pitch bend, all-notes-off) when the plugin takes MIDI;
//   5. state: save, scramble, load gives back the same parameters; truncated and garbage chunks do not crash;
//   6. lifecycle: open / suspend / resume / sample-rate change / close many times (run it under ASan for leaks);
//   7. one NaN in the input: does the output come back to finite within a second? (reported as a warning)
//   8. CPU: worst real-time factor seen in the storm on this machine (a warning below 4x; the MPC is slower).
// Exit code 0 = no hard failure (crash, non-finite output from finite input, a runaway over +48 dBFS, state
// round trip lost a value). Warnings are printed but do not fail the run.
//
// SPDX-License-Identifier: MIT
#ifndef GC_STRESS_H
#define GC_STRESS_H

#include "mpc_vst2_abi.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" AEffect* VSTPluginMain(audioMasterCallback host);

namespace gc {
namespace stress {

constexpr float kRunaway = 251.0f;  // +48 dBFS: a runaway, not a sound (hard failure)
constexpr float kHot = 16.0f;       // +24 dBFS: very hot; reported as a warning (a knob at max on a gain stage can do it)
inline int g_fails = 0, g_warns = 0;
inline double g_sr = 48000.0;
inline VstTimeInfo g_time{};

#define GC_STRESS_FAIL(...) do { ++g_fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)
#define GC_STRESS_WARN(...) do { ++g_warns; std::printf("warn: "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

inline VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    switch (op)
    {
        case audioMasterVersion: return 2400;
        case audioMasterGetSampleRate: return (VstIntPtr)g_sr;
        case audioMasterGetTime: return (VstIntPtr)&g_time;
        default: return 0;
    }
}

struct Rng
{
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
    uint32_t u() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (float)(u() >> 8) * (1.0f / 16777216.0f); }           // 0 .. 1
    float b() { return f() * 2.0f - 1.0f; }                                  // -1 .. 1
    int i(int n) { return (int)(u() % (uint32_t)n); }
};

enum Sig { kSilence, kNoise, kLoudNoise, kSine, kDC, kSquare12, kClicks, kDenormal, kNumSigs };
inline const char* kSigName[kNumSigs] = { "silence", "noise", "full-scale noise", "sine", "DC", "+12 dB square", "clicks",
                                   "denormal hiss" };

struct Plug
{
    AEffect* e = nullptr;
    int maxBlock = 512;
    std::vector<std::vector<float>> in, out;
    std::vector<float*> inP, outP;
    long long frames = 0;
    double secs = 0;

    VstIntPtr d(VstInt32 op, VstInt32 idx = 0, VstIntPtr v = 0, void* p = nullptr, float o = 0.0f)
    {
        return e->dispatcher(e, op, idx, v, p, o);
    }
    bool open(double sr, int block)
    {
        g_sr = sr;
        e = VSTPluginMain(&host);
        if (!e || e->magic != kEffectMagic) return false;
        maxBlock = block;
        d(effOpen);
        d(effSetSampleRate, 0, 0, nullptr, (float)sr);
        d(effSetBlockSize, 0, block);
        d(effMainsChanged, 0, 1);
        const int ch = std::max(2, std::max(e->numInputs, e->numOutputs));
        in.assign((size_t)ch, std::vector<float>((size_t)block, 0.0f));
        out.assign((size_t)ch, std::vector<float>((size_t)block, 0.0f));
        inP.resize((size_t)ch); outP.resize((size_t)ch);
        return true;
    }
    void close()
    {
        if (!e) return;
        d(effMainsChanged, 0, 0);
        d(effClose);
        e = nullptr;
    }
    bool synth() const { return (e->flags & effFlagsIsSynth) != 0 || e->numInputs == 0; }
    // run n frames; fill(ch, i) gives the input; returns peak (inf if any non-finite)
    template <class F> float run(int n, bool inPlace, F fill)
    {
        const int nin = e->numInputs, nout = e->numOutputs;
        for (int k = 0; k < std::max(nin, nout); ++k)
        {
            for (int i = 0; i < n; ++i) in[(size_t)k][(size_t)i] = k < nin ? fill(k, i) : 0.0f;
            inP[(size_t)k] = in[(size_t)k].data();
            outP[(size_t)k] = inPlace ? in[(size_t)k].data() : out[(size_t)k].data();
            if (!inPlace) std::fill(out[(size_t)k].begin(), out[(size_t)k].begin() + n, 0.0f);
        }
        g_time.sampleRate = g_sr;
        const auto t0 = std::chrono::steady_clock::now();
        e->processReplacing(e, inP.data(), outP.data(), n);
        secs += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        frames += n;
        g_time.samplePos += n;
        g_time.ppqPos += n / g_sr * g_time.tempo / 60.0;
        float pk = 0.0f;
        for (int k = 0; k < nout; ++k)
            for (int i = 0; i < n; ++i)
            {
                const float x = outP[(size_t)k][(size_t)i];
                if (!std::isfinite(x)) return INFINITY;
                pk = std::max(pk, std::fabs(x));
            }
        return pk;
    }
    void midi(const std::vector<VstMidiEvent>& ev)
    {
        if (ev.empty()) return;
        std::vector<char> mem(sizeof(VstEvents) + ev.size() * sizeof(void*));
        VstEvents* ve = reinterpret_cast<VstEvents*>(mem.data());
        ve->numEvents = (VstInt32)ev.size();
        ve->reserved = 0;
        for (size_t i = 0; i < ev.size(); ++i) ve->events[i] = (VstEvent*)&ev[i];
        d(effProcessEvents, 0, 0, ve);
    }
};

inline VstMidiEvent mev(int delta, int st, int d1, int d2)
{
    VstMidiEvent m{};
    m.type = kVstMidiType; m.byteSize = sizeof(VstMidiEvent); m.deltaFrames = delta;
    m.midiData[0] = (char)st; m.midiData[1] = (char)(d1 & 127); m.midiData[2] = (char)(d2 & 127);
    return m;
}

struct Gen
{
    Sig sig; Rng r; double ph = 0, inc; int n = 0;
    Gen(Sig s, uint32_t seed, double hz = 220.0) : sig(s), r(seed), inc(hz / g_sr) {}
    float next(int ch)
    {
        (void)ch;
        ++n;
        switch (sig)
        {
            case kSilence: return 0.0f;
            case kNoise: return 0.25f * r.b();
            case kLoudNoise: return r.b();
            case kSine: ph += inc; if (ph >= 1) ph -= 1; return 0.5f * (float)std::sin(6.283185307179586 * ph);
            case kDC: return 0.9f;
            case kSquare12: ph += inc; if (ph >= 1) ph -= 1; return ph < 0.5 ? 3.98f : -3.98f;
            case kClicks: return (n % 4410) == 0 ? 1.0f : 0.0f;
            case kDenormal: return 1e-38f * r.b();
            default: return 0.0f;
        }
    }
};

inline void playNotes(Plug& p, Rng& r, int blk)
{
    if (!p.synth() && r.f() > 0.3f) return;
    std::vector<VstMidiEvent> ev;
    const int n = r.i(6);
    for (int k = 0; k < n; ++k)
    {
        const int off = r.i(std::max(1, blk));
        const int kind = r.i(10);
        if (kind < 5) ev.push_back(mev(off, 0x90, 24 + r.i(84), 1 + r.i(127)));
        else if (kind < 8) ev.push_back(mev(off, 0x80, 24 + r.i(84), 0));
        else if (kind == 8) ev.push_back(mev(off, 0xB0, r.i(120), r.i(128)));
        else ev.push_back(mev(off, 0xE0, r.i(128), r.i(128)));
    }
    std::sort(ev.begin(), ev.end(), [](const VstMidiEvent& a, const VstMidiEvent& b) { return a.deltaFrames < b.deltaFrames; });
    p.midi(ev);
}

// 1. programs
inline void testPrograms(const char* name)
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        Plug p;
        if (!p.open(sr, 512)) { GC_STRESS_FAIL("VSTPluginMain gave no effect"); return; }
        const int np = std::max(1, p.e->numPrograms);
        for (int pr = 0; pr < np; ++pr)
        {
            p.d(effSetProgram, 0, pr);
            for (Sig s : { kNoise, kSine, kSilence })
            {
                Gen g(s, 11u + (uint32_t)pr);
                Rng r(5u + (uint32_t)pr);
                float pk = 0;
                const int blocks = (int)(sr * 1.5 / 512);
                for (int b = 0; b < blocks; ++b)
                {
                    if (p.synth() && b % 8 == 0)
                    {
                        std::vector<VstMidiEvent> ev{ mev(0, 0x90, 48 + (b / 8) % 24, 100) };
                        if (b >= 8) ev.insert(ev.begin(), mev(0, 0x80, 48 + (b / 8 - 1) % 24, 0));
                        p.midi(ev);
                    }
                    pk = std::max(pk, p.run(512, true, [&](int c, int) { return g.next(c); }));
                    if (!std::isfinite(pk)) break;
                }
                char pn[256] = {};
                p.d(effGetProgramNameIndexed, pr, 0, pn);
                if (!std::isfinite(pk)) GC_STRESS_FAIL("%s: program %d (%s) at %.0f Hz gives non-finite output from %s", name, pr, pn, sr, kSigName[s]);
                else if (pk > kRunaway) GC_STRESS_FAIL("%s: program %d (%s) at %.0f Hz runs away to %+.1f dBFS from %s", name, pr, pn, sr, 20 * std::log10(pk), kSigName[s]);
                else if (pk > kHot) GC_STRESS_WARN("%s: program %d (%s) at %.0f Hz peaks at %+.1f dBFS from %s", name, pr, pn, sr, 20 * std::log10(pk), kSigName[s]);
            }
        }
        p.close();
    }
}

// 2. storm
inline void testStorm(const char* name, double& worstRt, int seconds)
{
    for (int round = 0; round < 2; ++round)
    {
        const bool inPlace = round == 0;
        Plug p;
        if (!p.open(round ? 44100.0 : 48000.0, round ? 2048 : 512)) return;
        Rng r(1234u + (uint32_t)round);
        const long long total = (long long)(g_sr * seconds);
        long long done = 0;
        double slowSecs = 0; long long slowFrames = 0;
        float stormPeak = 0;
        while (done < total)
        {
            for (int i = 0; i < p.e->numParams; ++i)
                if (r.f() < 0.5f) p.e->setParameter(p.e, i, r.f() < 0.15f ? (r.f() < 0.5f ? 0.0f : 1.0f) : r.f());
            if (r.f() < 0.02f && p.e->numPrograms > 0) p.d(effSetProgram, 0, r.i(p.e->numPrograms));
            const Sig s = (Sig)r.i(kNumSigs);
            Gen g(s, r.u());
            const int segment = 2048 + r.i(16384);
            for (int k = 0; k < segment && done < total;)
            {
                const int blk = r.f() < 0.1f ? 1 + r.i(8) : 1 + r.i(p.maxBlock);
                playNotes(p, r, blk);
                const double before = p.secs;
                const float pk = p.run(blk, inPlace, [&](int c, int) { return g.next(c); });
                slowSecs += p.secs - before; slowFrames += blk;
                if (!std::isfinite(pk)) { GC_STRESS_FAIL("%s: storm (%s) gives non-finite output from %s", name, inPlace ? "in-place" : "separate buffers", kSigName[s]); p.close(); return; }
                if (pk > kRunaway) { GC_STRESS_FAIL("%s: storm (%s) runs away to %+.1f dBFS from %s", name, inPlace ? "in-place" : "separate buffers", 20 * std::log10(pk), kSigName[s]); p.close(); return; }
                stormPeak = std::max(stormPeak, pk);
                k += blk; done += blk;
                if (slowFrames >= (long long)g_sr)   // real-time factor per second of audio
                {
                    worstRt = std::min(worstRt, (slowFrames / g_sr) / std::max(slowSecs, 1e-9));
                    slowSecs = 0; slowFrames = 0;
                }
            }
        }
        if (stormPeak > kHot) GC_STRESS_WARN("%s: storm (%s) peaked at %+.1f dBFS", name, inPlace ? "in-place" : "separate buffers", 20 * std::log10(stormPeak));
        p.close();
    }
}

// 3. extremes
inline void testExtremes(const char* name)
{
    for (float v : { 0.0f, 1.0f, -1.0f, 2.0f })
    {
        Plug p;
        if (!p.open(48000.0, 512)) return;
        for (int i = 0; i < p.e->numParams; ++i) p.e->setParameter(p.e, i, v);
        for (Sig s : { kLoudNoise, kSquare12, kSilence })
        {
            Gen g(s, 3u);
            Rng nr(21u);
            float pk = 0;
            for (int b = 0; b < 200 && std::isfinite(pk); ++b)
            {
                if (b % 10 == 0) playNotes(p, nr, 512);
                pk = std::max(pk, p.run(512, true, [&](int c, int) { return g.next(c); }));
            }
            if (!std::isfinite(pk)) GC_STRESS_FAIL("%s: every parameter at %g gives non-finite output from %s", name, v, kSigName[s]);
            else if (pk > kRunaway) GC_STRESS_FAIL("%s: every parameter at %g runs away to %+.1f dBFS from %s", name, v, 20 * std::log10(pk), kSigName[s]);
            else if (pk > kHot) GC_STRESS_WARN("%s: every parameter at %g peaks at %+.1f dBFS from %s", name, v, 20 * std::log10(pk), kSigName[s]);
        }
        for (int i = 0; i < p.e->numParams; ++i)
        {
            const float got = p.e->getParameter(p.e, i);
            if (!(got >= 0.0f && got <= 1.0f)) { GC_STRESS_FAIL("%s: parameter %d reads %g after setParameter(%g)", name, i, got, v); break; }
        }
        p.close();
    }
}

// 5. state
inline void testState(const char* name)
{
    Plug p;
    if (!p.open(48000.0, 512)) return;
    Rng r(777u);
    for (int i = 0; i < p.e->numParams; ++i) p.e->setParameter(p.e, i, r.f());
    std::vector<float> want((size_t)p.e->numParams);
    for (int i = 0; i < p.e->numParams; ++i) want[(size_t)i] = p.e->getParameter(p.e, i);
    void* data = nullptr;
    const VstIntPtr size = p.d(effGetChunk, 0, 0, &data);
    if ((p.e->flags & effFlagsProgramChunks) && (size <= 0 || !data)) { GC_STRESS_FAIL("%s: chunks flagged but effGetChunk gave nothing", name); p.close(); return; }
    std::vector<uint8_t> saved;
    if (size > 0 && data) saved.assign((uint8_t*)data, (uint8_t*)data + size);
    for (int i = 0; i < p.e->numParams; ++i) p.e->setParameter(p.e, i, r.f());
    if (!saved.empty())
    {
        p.d(effSetChunk, 0, (VstIntPtr)saved.size(), saved.data());
        int bad = 0, first = -1;
        for (int i = 0; i < p.e->numParams; ++i)
            if (std::fabs(p.e->getParameter(p.e, i) - want[(size_t)i]) > 1e-4f) { ++bad; if (first < 0) first = i; }
        if (bad) GC_STRESS_FAIL("%s: state round trip lost %d parameter(s), first %d", name, bad, first);
        // hostile chunks: truncated, garbage, empty
        for (size_t cut : { saved.size() / 2, (size_t)3, (size_t)0 })
        {
            std::vector<uint8_t> t(saved.begin(), saved.begin() + (long)std::min(cut, saved.size()));
            p.d(effSetChunk, 0, (VstIntPtr)t.size(), t.empty() ? nullptr : t.data());
        }
        std::vector<uint8_t> junk(saved.size() + 64);
        for (auto& b : junk) b = (uint8_t)r.u();
        std::memcpy(junk.data(), saved.data(), std::min<size_t>(8, saved.size()));   // keep the magic, break the rest
        p.d(effSetChunk, 0, (VstIntPtr)junk.size(), junk.data());
        Gen g(kNoise, 9u);
        float pk = 0;
        for (int b = 0; b < 100; ++b) pk = std::max(pk, p.run(512, true, [&](int c, int) { return g.next(c); }));
        if (!std::isfinite(pk) || pk > kRunaway) GC_STRESS_FAIL("%s: after a broken chunk the output is %s", name, std::isfinite(pk) ? "a runaway" : "non-finite");
    }
    p.close();
}

// 6. lifecycle
inline void testLifecycle(const char* name)
{
    for (int k = 0; k < 20; ++k)
    {
        Plug p;
        if (!p.open(k % 2 ? 44100.0 : 48000.0, 64 << (k % 5))) { GC_STRESS_FAIL("%s: open %d failed", name, k); return; }
        Gen g(kNoise, (uint32_t)k + 1);
        for (int b = 0; b < 5; ++b) p.run(p.maxBlock, true, [&](int c, int) { return g.next(c); });
        p.d(effMainsChanged, 0, 0);
        p.d(effSetSampleRate, 0, 0, nullptr, 96000.0f); g_sr = 96000.0;
        p.d(effSetBlockSize, 0, p.maxBlock);
        p.d(effMainsChanged, 0, 1);
        float pk = 0;
        for (int b = 0; b < 5; ++b) pk = std::max(pk, p.run(p.maxBlock, true, [&](int c, int) { return g.next(c); }));
        if (!std::isfinite(pk) || pk > kRunaway) { GC_STRESS_FAIL("%s: after a sample-rate change the output is %s", name, std::isfinite(pk) ? "a runaway" : "non-finite"); p.close(); return; }
        p.close();
    }
}

// 7. one NaN
inline void testNaN(const char* name)
{
    Plug p;
    if (!p.open(48000.0, 512)) return;
    if (p.e->numInputs == 0) { p.close(); return; }
    Gen g(kNoise, 4u);
    for (int b = 0; b < 20; ++b) p.run(512, true, [&](int c, int) { return g.next(c); });
    p.run(512, true, [&](int c, int i) { return i == 100 ? NAN : g.next(c); });
    int bad = 0;
    for (int b = 0; b < 94; ++b) if (!std::isfinite(p.run(512, true, [&](int c, int) { return g.next(c); }))) ++bad;
    if (bad > 0) GC_STRESS_WARN("%s: one NaN in the input left the output non-finite for %s", name, bad >= 94 ? "good (still broken after 1 s)" : "a while");
    p.close();
}

inline int run(int argc, char** argv)
{
    const int seconds = argc > 1 ? std::max(1, std::atoi(argv[1])) : 10;
    g_time.sampleRate = 48000; g_time.tempo = 120; g_time.timeSigNumerator = 4; g_time.timeSigDenominator = 4;
    g_time.flags = kVstTransportPlaying | kVstTempoValid | kVstPpqPosValid | kVstTimeSigValid | kVstBarsValid;
    Plug probe;
    if (!probe.open(48000.0, 512)) { std::printf("FAIL: no effect\n"); return 1; }
    char nm[256] = "plugin";
    probe.d(45 /* effGetEffectName */, 0, 0, nm);
    const std::string name = nm;
    std::printf("%s: %d params, %d programs, %d in / %d out%s\n", nm, probe.e->numParams, probe.e->numPrograms,
                probe.e->numInputs, probe.e->numOutputs, probe.synth() ? ", instrument" : "");
    probe.close();
    double worst = 1e9;
    testPrograms(name.c_str());
    testStorm(name.c_str(), worst, seconds);
    testExtremes(name.c_str());
    testState(name.c_str());
    testLifecycle(name.c_str());
    testNaN(name.c_str());
    if (worst < 1e8)
    {
        std::printf("worst real-time factor in the storm: %.1fx (this machine)\n", worst);
        if (worst < 4.0) GC_STRESS_WARN("%s: under 4x real time on this machine in the storm (%.1fx)", name.c_str(), worst);
    }
    std::printf("%s: %d failure(s), %d warning(s)\n", name.c_str(), g_fails, g_warns);
    return g_fails ? 1 : 0;
}

} // namespace stress
} // namespace gc

#endif // GC_STRESS_H
