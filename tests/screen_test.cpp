// screen_test.cpp - the screen side, in real time through the plugin's VST2 entry point: a finger draws a curve and it
// shows, a tap swaps two boxes, a program change never draws or swaps, the announcements stay inside their budget, stop
// in silence, and none come from process().
#include "../src/Curvez.cpp"

static std::atomic<int> calls{ 0 }, fromAudio{ 0 };
static thread_local bool audioThread = false;

static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterAutomate) { ++calls; if (audioThread) ++fromAudio; }
    return 0;
}

int main()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what, double got) { std::printf("%s %s (%.3g)\n", ok ? "ok  " : "FAIL", what, got); fails += !ok; };
    auto rest = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    AEffect* e = VSTPluginMain(host);
    e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
    e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 48000.0f);
    e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0);
    e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
    rest(1500);
    check(calls < 60, "announcements on opening", calls);

    auto col = [&](int s, int i) { return e->getParameter(e, kCol0 + s * kPoints + i); };
    auto curveOf = [&](int s) { return (int)std::lround(e->getParameter(e, P(s, fCurve)) * (s == kTime ? kNumTimes - 1 : kNumShapes - 1)); };
    // a stroke across FILTER, from low on the left to high on the right
    e->setParameter(e, kPenX0 + 2 * kFilter + 1, 0.01f);
    for (int i = 0; i <= 40; ++i)
    {
        e->setParameter(e, kPenX0 + 2 * kFilter, (float)i / 40.0f);
        rest(3);
        e->setParameter(e, kPenX0 + 2 * kFilter + 1, (float)i / 40.0f);
        rest(22);
    }
    rest(600);
    check(curveOf(kFilter) == 0, "drawing turns the curve to Drawn", curveOf(kFilter));
    float worst = 0.0f;
    for (int i = 2; i < 62; ++i) worst = std::max(worst, std::fabs(col(kFilter, i) - ((float)i + 0.5f) / 64.0f));
    check(worst < 0.09f, "the drawn line follows the finger and shows", worst);

    worst = 0.0f;
    for (int go = 0; go < 4; ++go)                  // fast strokes, down at the far left each time, up and down by turns
    {
        rest(400);
        for (int i = 0; i <= 10; ++i)
        {
            const float h = (float)i / 10.0f;
            e->setParameter(e, kPenX0 + 2 * kFilter, 0.004f + 0.99f * h);
            e->setParameter(e, kPenX0 + 2 * kFilter + 1, go & 1 ? 1.0f - h : h);
            rest(16);
        }
        rest(600);
        for (int i = 2; i < 62; ++i) { const float h = ((float)i + 0.5f) / 64.0f; worst = std::max(worst, std::fabs(col(kFilter, i) - (go & 1 ? 1.0f - h : h))); }
    }
    check(worst < 0.12f, "a fast stroke keeps its beginning and leaves no gaps", worst);

    const float p1 = e->getParameter(e, kSlot0), p2 = e->getParameter(e, kSlot0 + 1);
    e->setParameter(e, kSwap0, e->getParameter(e, kSwap0) < 0.5f ? 1.0f : 0.0f);
    rest(200);
    check(e->getParameter(e, kSlot0) == p2 && e->getParameter(e, kSlot0 + 1) == p1, "a tap swaps two boxes", e->getParameter(e, kSlot0));

    int moved = 0;                                  // programs: the curve and the order must be exactly the program's
    std::vector<float> v((size_t)kNumParams);
    for (int p = 1; p < (int)programs().size(); p += 3)
    {
        e->dispatcher(e, effSetProgram, 0, p, nullptr, 0);
        rest(250);
        valuesOf(programs()[(size_t)p], v.data());
        for (int s = 0; s < kNumShapers; ++s) moved += curveOf(s) != (int)v[(size_t)P(s, fCurve)];
        for (int k = 0; k < kNumShapers; ++k) moved += (int)std::lround(e->getParameter(e, kSlot0 + k) * 7.0f) != (int)v[(size_t)(kSlot0 + k)];
    }
    check(moved == 0, "programs arrive untouched by the pen and the swaps", moved);

    for (int s = 0; s < kNumShapers; ++s) { e->setParameter(e, P(s, fOn), 1.0f); e->setParameter(e, P(s, fMix), 1.0f); }
    float l[480], r[480]; float* io[2] = { l, r };
    for (int i = 0; i < 480; ++i) l[i] = r[i] = 0.0f;
    for (int b = 0; b < 200; ++b) e->processReplacing(e, io, io, 480);      // the family's report after a preset pick goes out here
    audioThread = true;
    uint32_t seed = 1;
    auto play = [&](double seconds, float amp, bool turn) {
        const int before = calls;
        const auto start = std::chrono::steady_clock::now();
        for (int b = 0; b < (int)(seconds * 100); ++b)
        {
            for (int i = 0; i < 480; ++i) { seed = seed * 1664525u + 1013904223u; l[i] = r[i] = amp * (float)(int32_t)seed / 2147483648.0f; }
            if (turn) e->setParameter(e, P(kVolume, fCurve), (float)(b % 35) / 34.0f);
            e->processReplacing(e, io, io, 480);
            std::this_thread::sleep_until(start + std::chrono::milliseconds(10 * (b + 1)));
        }
        return (int)((calls - before) / seconds);
    };
    const int music = play(3, 0.5f, false), turning = play(3, 0.5f, true);
    e->setParameter(e, P(kNoise, fOn), 0.0f);       // NOISE makes sound of its own
    play(6, 0.0f, false);
    const int silence = play(2, 0.0f, false);
    check(music > 60 && music < 400, "announcements a second with music, all eight on", music);
    check(turning < 1200, "and while Curve is being turned fast: within budget", turning);
    check(silence == 0, "none in silence", silence);
    check(fromAudio == 0, "none from process()", fromAudio);
    e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0);
    e->dispatcher(e, effClose, 0, 0, nullptr, 0);
    return fails ? 1 : 0;
}
