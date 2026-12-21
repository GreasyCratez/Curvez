// render_demos.cpp - renders a plucked-guitar riff (Karplus-Strong, 120 BPM, our own) through every Curvez program
// into WAV files, so the programs can be heard on a computer. Not part of the test run.
// Build: python -m ziglang c++ -std=c++17 -O2 -I<sdk>/framework tests/render_demos.cpp -o build/render_demos.exe
// Run:   build/render_demos.exe <out folder>
#include "../src/Curvez.cpp"

#include <cstdio>
#include <string>
#include <vector>

static const double FS = 48000.0;
static VstTimeInfo g_t{};
static VstIntPtr hostCb(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    switch (op)
    {
        case audioMasterVersion: return 2400;
        case audioMasterGetSampleRate: return (VstIntPtr)FS;
        case audioMasterGetTime: return (VstIntPtr)&g_t;
        default: return 0;
    }
}

// a Karplus-Strong guitar: E minor 9 strums and single notes, 8 bars at 120 BPM
static std::vector<float> riff(int n)
{
    std::vector<float> out((size_t)n, 0.0f);
    struct Ev { double beat; float hz; float amp; };
    std::vector<Ev> ev;
    const float chordA[5] = { 82.41f, 123.47f, 164.81f, 196.0f, 246.94f };   // E2 B2 E3 G3 B3
    const float chordB[5] = { 110.0f, 164.81f, 220.0f, 261.63f, 329.63f };   // A2 E3 A3 C4 E4
    for (int bar = 0; bar < 8; ++bar)
    {
        const float* c = (bar & 2) ? chordB : chordA;
        for (int k = 0; k < 5; ++k) ev.push_back({ bar * 4.0 + k * 0.03, c[k], 0.22f });
        for (int k = 0; k < 5; ++k) ev.push_back({ bar * 4.0 + 2.5 + k * 0.025, c[k], 0.16f });
        ev.push_back({ bar * 4.0 + 1.5, c[4] * 2.0f, 0.18f });
        ev.push_back({ bar * 4.0 + 3.5, c[3] * 2.0f, 0.18f });
    }
    uint32_t r = 12345;
    for (const Ev& e : ev)
    {
        const int start = (int)(e.beat * 0.5 * FS);
        const int len = (int)(FS / e.hz);
        std::vector<float> buf((size_t)len);
        for (float& x : buf) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; x = ((float)(r >> 8) / 8388608.0f - 1.0f) * e.amp; }
        int p = 0;
        for (int i = start; i < n && i < start + (int)(3.0 * FS); ++i)
        {
            const int q = (p + 1) % len;
            const float y = 0.5f * (buf[(size_t)p] + buf[(size_t)q]) * 0.996f;
            out[(size_t)i] += buf[(size_t)p];
            buf[(size_t)p] = y;
            p = q;
        }
    }
    return out;
}

static void writeWav(const std::string& path, const std::vector<float>& L, const std::vector<float>& R)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t n = (uint32_t)L.size(), bytes = n * 4;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(2); u32((uint32_t)FS); u32((uint32_t)FS * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(bytes);
    for (uint32_t i = 0; i < n; ++i)
    {
        const int16_t a = (int16_t)std::lround(std::clamp(L[i], -1.0f, 1.0f) * 32767.0f);
        const int16_t b = (int16_t)std::lround(std::clamp(R[i], -1.0f, 1.0f) * 32767.0f);
        std::fwrite(&a, 2, 1, f); std::fwrite(&b, 2, 1, f);
    }
    std::fclose(f);
}

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    const int n = (int)(16.5 * FS);
    const std::vector<float> src = riff(n);
    writeWav(dir + "/00 dry.wav", src, src);
    const auto& progs = programs();
    for (size_t k = 0; k < progs.size(); ++k)
    {
        g_t = VstTimeInfo{}; g_t.sampleRate = FS; g_t.tempo = 120.0;
        g_t.flags = kVstTempoValid | kVstPpqPosValid | kVstTransportPlaying;
        AEffect* e = VSTPluginMain(&hostCb);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0); e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, (float)FS);
        e->dispatcher(e, effSetBlockSize, 0, 256, nullptr, 0); e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
        e->dispatcher(e, effSetProgram, 0, (VstIntPtr)k, nullptr, 0);
        std::vector<float> L((size_t)n), R((size_t)n), a(256), b(256);
        for (int i = 0; i < n; i += 256)
        {
            const int m = std::min(256, n - i);
            for (int j = 0; j < m; ++j) a[(size_t)j] = b[(size_t)j] = src[(size_t)(i + j)];
            float* io[2] = { a.data(), b.data() };
            e->processReplacing(e, io, io, m);
            for (int j = 0; j < m; ++j) { L[(size_t)(i + j)] = a[(size_t)j]; R[(size_t)(i + j)] = b[(size_t)j]; }
            g_t.samplePos += m; g_t.ppqPos += m / FS * 2.0;
        }
        e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0); e->dispatcher(e, effClose, 0, 0, nullptr, 0);
        char name[96]; std::snprintf(name, sizeof name, "/%02d %s.wav", (int)k, progs[k].name);
        std::string fn = name; for (char& c : fn) if (c == ':') c = '-';
        writeWav(dir + fn, L, R);
    }
    std::printf("rendered %d programs to %s\n", (int)progs.size(), dir.c_str());
    return 0;
}
