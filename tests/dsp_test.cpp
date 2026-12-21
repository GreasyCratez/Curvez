// dsp_test.cpp - measures Curvez' engine directly. Build and run: python tools/run_tests.py
#include <cstdio>
#include <functional>
#include <string>

#include "../src/cvz_engine.h"
#include "../src/cvz_programs.h"

using namespace cvz;

static int g_fails = 0;
static void check(bool ok, const char* what, double got, const char* unit = "")
{
    std::printf("%s  %-58s %10.3f %s\n", ok ? "ok  " : "FAIL", what, got, unit);
    if (!ok) ++g_fails;
}

struct Rig
{
    std::unique_ptr<Engine> e = std::make_unique<Engine>();
    Settings s{};
    float fs = 48000;
    double beat = 0, bpm = 120;
    bool play = true;
    explicit Rig(float rate = 48000) : fs(rate)
    {
        std::vector<float> v((size_t)kNumParams);
        defaults(v.data());
        std::copy(v.begin(), v.begin() + kNumSound, s.v);
        s.v[P(kVolume, fMix)] = 0; s.v[P(kVolume, fA)] = 0; s.v[kLevel] = 0;
        e->prepare(fs);
    }
    float& at(int i) { return s.v[i]; }
    void program(int i)
    {
        std::vector<float> v((size_t)kNumParams);
        valuesOf(programs()[(size_t)i], v.data());
        std::copy(v.begin(), v.begin() + kNumSound, s.v);
    }
    void run(std::vector<float>& l, std::vector<float>& r, int block = 128)
    {
        for (size_t i = 0; i < l.size(); i += (size_t)block)
        {
            const int n = (int)std::min(l.size() - i, (size_t)block);
            e->set(s);
            Clock c; c.beat = beat; c.bpm = bpm; c.playing = play;
            e->process(&l[i], &r[i], &l[i], &r[i], n, c);
            if (play) beat += n * bpm / 60.0 / fs;
        }
    }
    void warm(double sec = 0.25) { std::vector<float> a((size_t)(sec * fs), 0.0f), b = a; run(a, b); }
};

static std::vector<float> sine(double hz, double sec, float amp, double fs = 48000, double ph = 0)
{
    std::vector<float> v((size_t)(sec * fs));
    for (size_t i = 0; i < v.size(); ++i) v[i] = amp * (float)std::sin(6.283185307179586 * (hz * (double)i / fs + ph));
    return v;
}
static std::vector<float> noise(double sec, float amp, uint32_t seed = 7)
{
    Rng r; r.s = seed;
    std::vector<float> v((size_t)(sec * 48000));
    for (float& x : v) x = amp * r.bi();
    return v;
}
static double rms(const std::vector<float>& v, size_t a = 0, size_t b = 0)
{
    if (b == 0) b = v.size();
    double s = 0; for (size_t i = a; i < b; ++i) s += (double)v[i] * v[i];
    return std::sqrt(s / (double)(b - a));
}
static double dB(double x) { return 20 * std::log10(std::max(x, 1e-12)); }
static double tone(const std::vector<float>& v, size_t a, size_t b, double hz, double fs = 48000)      // amplitude at hz, Hann window
{
    double c = 0, s = 0, w = 0;
    for (size_t i = a; i < b; ++i)
    {
        const double h = 0.5 - 0.5 * std::cos(6.283185307179586 * (double)(i - a) / (double)(b - a)), p = 6.283185307179586 * hz * (double)i / fs;
        c += h * v[i] * std::cos(p); s += h * v[i] * std::sin(p); w += h;
    }
    return 2 * std::sqrt(c * c + s * s) / w;
}
// the beat the host will be at when frame 0 of the next run starts = a whole number of `beats`
static void align(Rig& g, double beats) { std::vector<float> a, b; const double left = (std::ceil(g.beat / beats + 1e-9) * beats - g.beat) * 60 / g.bpm * g.fs; a.assign((size_t)std::llround(left), 0.0f); b = a; g.run(a, b); }

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // ---- untouched when nothing is turned up
    {
        Rig g; g.warm();
        const std::vector<float> x = noise(1, 0.5f); std::vector<float> l = x, r = noise(1, 0.5f, 9), r0 = r;
        g.run(l, r);
        double d = 0; for (size_t i = 0; i < l.size(); ++i) d = std::max({ d, (double)std::fabs(l[i] - x[i]), (double)std::fabs(r[i] - r0[i]) });
        check(d < 1e-6, "all Mix at 0: output = input", d);
    }
    // ---- every curve ends where it should and stays in range
    {
        auto c = std::make_unique<Curve>(); auto t = std::make_unique<Table>();
        double worst = 0; int gaps = 0;
        for (int s : { (int)kTime, (int)kVolume })
            for (int i = 1; i < (s == kTime ? kNumTimes : kNumShapes); ++i)
            {
                buildCurve(*c, s, i, nullptr);
                double x = 0;
                for (int k = 0; k < c->n; ++k) { if (std::fabs(c->s[k].x0 - x) > 1e-6) ++gaps; x = c->s[k].x0 + 1 / c->s[k].inv; }
                if (std::fabs(x - 1) > 1e-6) ++gaps;
                for (int k = 0; k < 4096; ++k) { const double y = c->eval(k / 4096.0); worst = std::max({ worst, y - 1, -y }); }
                t->build(*c, 0.5f);
                for (int k = 0; k <= Table::N; ++k) worst = std::max({ worst, (double)t->t[k] - 1, -(double)t->t[k] });
            }
        check(gaps == 0, "curves: pieces join from 0 to 1", gaps);
        check(worst < 1e-4, "curves: nothing outside 0..1", worst);
    }
    // ---- Half speed is in tune
    for (double fs : { 44100.0, 48000.0 })
    {
        Rig g((float)fs); g.at(P(kTime, fMix)) = 100; g.warm(2.0); align(g, 4);
        std::vector<float> l = sine(440, 4, 0.4f, fs), r = l; g.run(l, r);
        const size_t a = (size_t)(2.3 * fs), b = (size_t)(3.7 * fs);
        const double want = tone(l, a, b, 220, fs), off = tone(l, a, b, 220 * std::pow(2, 10 / 1200.0), fs);
        check(want > 0.38 && off < want * 0.2, "Half Speed: 440 Hz comes out at 220 Hz (amplitude)", want);
        double resid = 0;                              // what is not 220 Hz
        for (double h : { 110.0, 330.0, 440.0, 660.0, 880.0, 1100.0 }) resid = std::max(resid, tone(l, a, b, h, fs));
        check(dB(resid / want) < -70, "Half Speed: strongest other tone", dB(resid / want), "dB");
    }
    // ---- drawn half speed (64 points) is in tune too
    {
        Rig g; g.at(P(kTime, fMix)) = 100; g.at(P(kTime, fCurve)) = 0;
        for (int i = 0; i < kPoints; ++i) g.e->shared.point[kTime][i].store((float)(1 - 0.5 * (i + 0.5) / kPoints));
        g.e->shared.version[kTime].fetch_add(1);
        g.warm(2.0); align(g, 4);
        std::vector<float> l = sine(440, 4, 0.4f), r = l; g.run(l, r);
        check(tone(l, 48000 * 23 / 10, 48000 * 37 / 10, 220) > 0.37, "Drawn half speed: 220 Hz amplitude", tone(l, 48000 * 23 / 10, 48000 * 37 / 10, 220));
    }
    // ---- TIME: repeats hold the beat, jumps do not click
    {
        Rig g; g.at(P(kTime, fMix)) = 100; g.at(P(kTime, fCurve)) = tRep4; g.warm(2.0); align(g, 4);
        std::vector<float> l(96000, 0.0f), r; l[1000] = 0.5f; r = l; g.run(l, r);
        int hits = 0; for (int k = 0; k < 4; ++k) { float p = 0; for (int i = -3; i < 6; ++i) p = std::max(p, std::fabs(l[(size_t)(1000 + k * 24000 + 2 + i)])); hits += p > 0.4f; }
        check(hits == 4, "Repeat 4: one click comes back four times, on time", hits);
    }
    for (int cv : { (int)tRep8, (int)tHalf, (int)tShuf16, (int)tScratch, (int)tBack4 })
    {
        Rig g; g.at(P(kTime, fMix)) = 100; g.at(P(kTime, fCurve)) = (float)cv; g.warm(2.2);
        std::vector<float> l = sine(110, 4, 0.5f), r = l; g.run(l, r);
        double j = 0; for (size_t i = 24000; i < l.size(); ++i) j = std::max(j, (double)std::fabs(l[i] - 2 * l[i - 1] + l[i - 2]));
        check(j < 0.02, (std::string("no click: ") + kTimeNames[cv]).c_str(), j);
    }
    // ---- curves locked to the song; Hit starts them from the sound
    {
        Rig g; g.at(P(kVolume, fMix)) = 100; g.at(P(kVolume, fDepth)) = 100; g.at(P(kVolume, fCurve)) = sDuck; g.warm(1); align(g, 1);
        std::vector<float> l = sine(1000, 2, 0.5f), r = l; g.run(l, r);
        double low = 0, high = 1;
        for (int b = 0; b < 4; ++b) { low = std::max(low, rms(l, (size_t)(b * 24000 + 200), (size_t)(b * 24000 + 600))); high = std::min(high, rms(l, (size_t)(b * 24000 + 18000), (size_t)(b * 24000 + 23000))); }
        check(dB(low / 0.3536) < -40, "Duck: level right after each beat", dB(low / 0.3536), "dB");
        check(std::fabs(dB(high / 0.3536)) < 0.2, "Duck: level at the end of each beat", dB(high / 0.3536), "dB");
    }
    {
        Rig g; g.at(P(kVolume, fMix)) = 100; g.at(P(kVolume, fCurve)) = sDuckLate; g.at(P(kVolume, fRun)) = 1; g.at(P(kVolume, fDepth)) = 100; g.warm(1);
        std::vector<float> l(48000, 0.0f), r; for (int i = 13000; i < 48000; ++i) l[(size_t)i] = 0.4f * std::sin((float)i * 0.13f); r = l; g.run(l, r);
        check(rms(l, 13600, 18000) < 0.01, "Hit: the curve starts with the sound", rms(l, 13600, 18000));
        check(rms(l, 40000, 48000) > 0.25, "Hit: and rests open afterwards", rms(l, 40000, 48000));
    }
    // ---- hard gates do not click more than 0.4 ms edges must
    // ---- band split adds up flat, with Mix in between as well
    {
        double worst = 0;
        for (double hz : { 40., 80., 120., 160., 220., 400., 900., 1800., 2500., 3500., 7000., 12000. })
        {
            Rig g; g.at(P(kVolume, fMix)) = 100; g.at(P(kVolume, fCurve)) = sFlat; g.at(P(kVolume, fBand)) = 2; g.at(P(kDrive, fMix)) = 100; g.at(P(kDrive, fDepth)) = 100;
            g.at(P(kDrive, fB)) = 0; g.at(P(kDrive, fBand)) = 1; g.at(kMixAll) = 50; g.warm();
            std::vector<float> l = sine(hz, 1, 0.3f), r = l; g.run(l, r);
            worst = std::max(worst, std::fabs(dB(tone(l, 12000, 48000, hz) / 0.3)));
        }
        check(worst < 0.1, "two bands split, Mix 50: level error 40 Hz .. 12 kHz", worst, "dB");
    }
    // ---- DRIVE: aliasing and loudness
    for (int st = 0; st < kNumDrive; ++st)
    {
        Rig g; g.at(P(kDrive, fMix)) = 100; g.at(P(kDrive, fCurve)) = sFlat; g.at(P(kDrive, fDepth)) = 100; g.at(P(kDrive, fA)) = (float)st; g.at(P(kDrive, fB)) = 18; g.warm();
        const double hz = 2489.0;
        std::vector<float> l = sine(hz, 1.5, 0.35f), r = l; g.run(l, r);
        double al = 0; for (int k = 8; k < 40; ++k) { double f = std::fmod(k * hz, 48000); if (f > 24000) f = 48000 - f; if (f < 15000 && f > 60) al = std::max(al, tone(l, 24000, 72000, f)); }
        char t[80]; std::snprintf(t, sizeof t, "%s at 18 dB: loudest alias below 15 kHz", kDriveNames[st]);
        check(dB(al / 0.35) < (st == kNumDrive - 1 || st == 8 ? -30 : -40), t, dB(al / 0.35), "dB");
    }
    {
        std::vector<float> src = sine(110, 4, 0.0f);   // a plucked line
        for (size_t i = 0; i < src.size(); ++i) { const double t = std::fmod((double)i / 48000, 0.5), f = 110 * (1 + (int)((double)i / 24000) % 3 * 0.5); for (int h = 1; h < 8; ++h) src[i] += (float)(0.35 / h * std::exp(-4 * t) * std::sin(6.2831853 * f * h * t)); }
        const double in = rms(src);
        double lo = 99, hi = -99;
        for (int st = 0; st < kNumDrive; ++st) for (int d : { 6, 12, 24, 36 })
        {
            Rig g; g.at(P(kDrive, fMix)) = 100; g.at(P(kDrive, fCurve)) = sFlat; g.at(P(kDrive, fDepth)) = 100; g.at(P(kDrive, fA)) = (float)st; g.at(P(kDrive, fB)) = (float)d; g.warm();
            std::vector<float> l = src, r = src; g.run(l, r);
            const double x = dB(rms(l) / in); lo = std::min(lo, x); hi = std::max(hi, x); if (x < -3) std::printf("      %s at %d dB: %.1f dB\n", kDriveNames[st], d, x);
        }
        check(hi < 4 && lo > -5, "DRIVE: quietest style and setting against the input", lo, "dB");
        check(hi < 4, "DRIVE: loudest style and setting", hi, "dB");
        // every filter type at a musical setting
        for (int ty = 0; ty < kNumFilter; ++ty)
        {
            Rig g; g.at(P(kFilter, fMix)) = 100; g.at(P(kFilter, fCurve)) = sFlat; g.at(P(kFilter, fDepth)) = 100; g.at(P(kFilter, fA)) = (float)ty; g.warm();
            double best = -99, peak = 0;
            for (int hz : { 300, 1000, 4000 }) for (int q : { 30, 100 })
            {
                g.at(P(kFilter, fB)) = (float)hz; g.at(P(kFilter, fC)) = (float)q;
                std::vector<float> l = src, r = src; g.run(l, r);
                best = std::max(best, dB(rms(l) / in)); for (float x : l) peak = std::max(peak, (double)std::fabs(x));
            }
            check(best > -12 && best < 5 && peak < 1.0, (std::string("FILTER ") + kFilterNames[ty] + ": loudest of six settings").c_str(), best, "dB");
        }
        for (int ty = 0; ty < kNumNoise; ++ty)
        {
            Rig g; g.at(P(kNoise, fMix)) = 100; g.at(P(kNoise, fEnv)) = 0; g.at(P(kNoise, fA)) = (float)ty; g.at(P(kNoise, fB)) = 100; g.warm(1);
            std::vector<float> l = src, r = src; g.run(l, r);
            for (size_t i = 0; i < l.size(); ++i) l[i] -= src[i];
            const double x = dB(rms(l) / in);
            check(x > -14 && x < 8, (std::string("NOISE ") + kNoiseNames[ty] + ": level at 100 against the sound").c_str(), x, "dB");
        }
        for (float b : { 3.0f, 8.0f }) for (float c : { 0.0f, 50.0f, 100.0f })
        {
            Rig g; g.at(P(kCrush, fMix)) = 100; g.at(P(kCrush, fCurve)) = sFlat; g.at(P(kCrush, fA)) = b; g.at(P(kCrush, fC)) = c; g.warm();
            std::vector<float> l = src, r = src; g.run(l, r);
            char t[60]; std::snprintf(t, sizeof t, "CRUSH %.0f bit, Crunch %.0f: level", (double)b, (double)c);
            check(std::fabs(dB(rms(l) / in)) < 5, t, dB(rms(l) / in), "dB");
        }
        for (float q : { 30.0f, 60.0f, 100.0f })
        {
            Rig g; g.at(P(kVolume, fMix)) = 100; g.at(P(kVolume, fCurve)) = sFlat; g.at(P(kVolume, fB)) = q; g.warm();
            std::vector<float> l = src, r = src; g.run(l, r);
            check(std::fabs(dB(rms(l) / in)) < 4.5, "VOLUME Squeeze: level", dB(rms(l) / in), "dB");
        }
    }
    // ---- WIDTH: mono stays what it was
    {
        Rig g; g.at(P(kWidth, fMix)) = 100; g.at(P(kWidth, fC)) = 100; g.warm();
        const std::vector<float> x = noise(1, 0.15f); std::vector<float> l = x, r = x; g.run(l, r);
        double d = 0, sd = 0; for (size_t i = 12000; i < l.size(); ++i) { d = std::max(d, (double)std::fabs(0.5f * (l[i] + r[i]) - x[i])); sd += std::pow(0.5 * (l[i] - r[i]), 2); }
        check(d < 1e-4, "Space: the mono sum is untouched", d);
        check(std::sqrt(sd / 36000) > 0.02, "Space: and there is a side", std::sqrt(sd / 36000));
    }
    // ---- BENT off = not there, whatever its knobs say
    {
        Rig a, b; a.program(2); b.program(2);
        for (int i = kLoop; i < kBend; ++i) b.at(i) = i == kPatch ? 2.0f : 80.0f;
        std::vector<float> l = noise(2, 0.3f), r = l, l2 = l, r2 = l; a.run(l, r); b.run(l2, r2);
        double d = 0; for (size_t i = 0; i < l.size(); ++i) d = std::max(d, (double)std::fabs(l[i] - l2[i]));
        check(d == 0, "Bend off: bit for bit the same", d);
    }
    // ---- block size does not change the sound
    {
        Rig a, b; a.program(17); b.program(17); a.warm(0.5); b.warm(0.5);
        std::vector<float> l = noise(1, 0.3f), r = l, l2 = l, r2 = l; a.run(l, r, 512); b.run(l2, r2, 64);
        double d = 0; for (size_t i = 0; i < l.size(); ++i) d = std::max(d, (double)std::fabs(l[i] - l2[i]));
        check(d < 1e-3, "blocks of 512 and of 64 sound the same", d);
    }
    // ---- audio-rate speeds: 5.24 kHz full depth, no 8-sample alias, 32x clamp, all 8 shapers stable
    {
        // VOLUME at 5.24 kHz: 1000 Hz carrier -> clean AM sidebands at 4240 Hz & 6240 Hz (not rolled off by ease())
        Rig g; g.at(P(kVolume, fMix)) = 100; g.at(P(kVolume, fCurve)) = sSine; g.at(P(kVolume, fLength)) = L5240;
        g.at(P(kVolume, fDepth)) = 100; g.at(P(kVolume, fSmooth)) = 0; g.warm(0.2);
        std::vector<float> l = sine(1000, 1.0, 0.5f), r = l; g.run(l, r);
        const double sb = tone(l, 12000, 44000, 6240), carrier = tone(l, 12000, 44000, 1000);
        check(dB(sb / carrier) > -11.0, "VOLUME 5.24 kHz: 6240 Hz AM sideband vs carrier", dB(sb / carrier), "dB");
    }
    {
        // FILTER at 5.24 kHz: per-sample modulation -> real 4240/6240 Hz sidebands beat old 8-sample alias (1760 Hz)
        Rig g; g.at(P(kFilter, fMix)) = 100; g.at(P(kFilter, fCurve)) = sSine; g.at(P(kFilter, fLength)) = L5240;
        g.at(P(kFilter, fA)) = flLow12; g.at(P(kFilter, fB)) = 6000; g.at(P(kFilter, fC)) = 40;
        g.at(P(kFilter, fDepth)) = 85; g.at(P(kFilter, fSmooth)) = 0; g.warm(0.2);
        std::vector<float> l = sine(1000, 1.0, 0.4f), r = l; g.run(l, r);
        const double realSb = std::max(tone(l, 12000, 44000, 4240), tone(l, 12000, 44000, 6240));
        const double oldAlias = std::max(tone(l, 12000, 44000, 1760), tone(l, 12000, 44000, 240));
        check(realSb > 0.02 && dB(realSb / oldAlias) > 20.0, "FILTER 5.24 kHz: real sideband over old 8-sample alias", dB(realSb / oldAlias), "dB");
    }
    {
        // Speed 32x on 1/128 at 120 BPM (= 2048 Hz) and on 440 Hz (clamped to 5240 Hz)
        Rig g; g.at(kSpeed) = (float)(kNumSpeeds - 1); g.at(P(kVolume, fMix)) = 100; g.at(P(kVolume, fCurve)) = sSine;
        g.at(P(kVolume, fLength)) = L128; g.at(P(kVolume, fDepth)) = 100; g.at(P(kVolume, fSmooth)) = 0; g.warm(0.2);
        std::vector<float> l = sine(1000, 1.0, 0.5f), r = l; g.run(l, r);
        check(tone(l, 12000, 44000, 3048) > 0.05, "Speed 32x + 1/128 (2048 Hz): 3048 Hz sideband", tone(l, 12000, 44000, 3048));

        Rig g2; g2.at(kSpeed) = (float)(kNumSpeeds - 1); g2.at(P(kVolume, fMix)) = 100; g2.at(P(kVolume, fCurve)) = sSine;
        g2.at(P(kVolume, fLength)) = L440; g2.at(P(kVolume, fDepth)) = 100; g2.at(P(kVolume, fSmooth)) = 0; g2.warm(0.2);
        std::vector<float> l2 = sine(1000, 1.0, 0.5f), r2 = l2; g2.run(l2, r2);
        check(tone(l2, 12000, 44000, 6240) > 0.05, "Speed 32x + 440 Hz clamps cleanly to 5.24 kHz", tone(l2, 12000, 44000, 6240));
    }
    {
        // All 8 shapers active together at 5.24 kHz + 32x (including TIME 20 ms range, DRIVE, FILTER, CRUSH): finite & bounded
        Rig g; g.at(kSpeed) = (float)(kNumSpeeds - 1);
        for (int s = 0; s < kNumShapers; ++s)
        {
            g.at(P(s, fMix)) = 80; g.at(P(s, fLength)) = L5240; g.at(P(s, fDepth)) = 100; g.at(P(s, fSmooth)) = 0;
            g.at(P(s, fCurve)) = s == kTime ? (float)tSine : (float)sSine;
        }
        g.at(P(kTime, fA)) = 1;  // 20 ms range (would thrash heads without the audio-rate threshold)
        g.at(P(kDrive, fB)) = 24; g.at(P(kDrive, fE)) = -30; g.at(P(kFilter, fC)) = 75; g.at(P(kCrush, fC)) = 50;
        g.warm(0.25);
        std::vector<float> l = noise(1.0, 0.3f), r = noise(1.0, 0.3f, 11); g.run(l, r);
        float pk = 0; bool ok = true;
        for (size_t i = 0; i < l.size(); ++i) { ok = ok && std::isfinite(l[i]) && std::isfinite(r[i]); pk = std::max({ pk, std::fabs(l[i]), std::fabs(r[i]) }); }
        check(ok && pk <= 0.951f && rms(l) > 0.01, "All 8 shapers at 5.24 kHz x 32x: finite & bounded", pk);
    }
    // ---- all programs: level, peak, and a long song position
    {
        std::vector<float> src(48000 * 8);
        for (size_t i = 0; i < src.size(); ++i)        // kick, hat, plucked chords at 120
        {
            const double t = (double)i / 48000, k = std::fmod(t, 0.5), h = std::fmod(t + 0.25, 0.25), c = std::fmod(t, 1.0); static Rng n;
            src[i] = (float)(0.55 * std::exp(-9 * k) * std::sin(6.2831853 * (50 * k + 9 * (1 - std::exp(-28 * k)))) + 0.12 * std::exp(-60 * h) * n.bi()
                     + 0.09 * std::exp(-2.5 * c) * (std::sin(6.2831853 * 220 * t) + std::sin(6.2831853 * 277.18 * t) + std::sin(6.2831853 * 329.63 * t) + 0.5 * std::sin(6.2831853 * 880 * t)));
        }
        const double in = rms(src);
        for (size_t p = 0; p < programs().size(); ++p)
        {
            Rig g; g.program((int)p); g.beat = 4096; g.warm(0.5); align(g, 32);
            std::vector<float> l = src, r = src; g.run(l, r);
            float pk = 0; bool ok = true; for (size_t i = 0; i < l.size(); ++i) { ok = ok && std::isfinite(l[i]) && std::isfinite(r[i]); pk = std::max({ pk, std::fabs(l[i]), std::fabs(r[i]) }); }
            const double x = dB(std::sqrt(0.5 * (rms(l) * rms(l) + rms(r) * rms(r))) / in);
            char t[80]; std::snprintf(t, sizeof t, "%02d %s  (peak %.2f)", (int)p, programs()[p].name, (double)pk);
            check(ok && pk <= 0.951f && x > -7 && x < 3, t, x, "dB");
        }
    }
    std::printf("\n%d failed\n", g_fails);
    return g_fails ? 1 : 0;
}
