#pragma once
// test_channeleq.cpp - EZS-025 P6. Standalone: cl /std:c++17 /O2 /W4. No device, no audio API.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>
#include "ChannelEq.h"

namespace ez::eqchecks {
using namespace ez::mix;
using ez::micchain::kMaxChannels;
static int g_fail = 0, g_n = 0;
#define CHK(c, ...) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d %s | ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static std::vector<float> noise(int n, int ch, unsigned seed) {
    std::vector<float> v((size_t)n * ch); unsigned s = seed;
    for (auto& x : v) { s = s * 1664525u + 1013904223u; x = ((s >> 8) & 0xFFFF) / 32768.f - 1.f; x *= 0.5f; }
    return v;
}
static ChannelEqParams boost(float freq, float gain, float q = 1.f) {
    ChannelEqParams p; p.bands[0].type = EqBandType::Bell; p.bands[0].enabled = true;
    p.bands[0].freqHz = freq; p.bands[0].gainDb = gain; p.bands[0].q = q; return p;
}
static void runBlocks(ChannelEqBank& b, int idx, std::vector<float>& x, int ch, int blk) {
    int frames = (int)x.size() / ch;
    for (int i = 0; i < frames; i += blk) { int n = std::min(blk, frames - i); b.process(idx, x.data() + (size_t)i * ch, n, ch); }
}

static void testRate(double sr) {
    std::printf("== sample rate %.0f\n", sr);
    // flat = bit-exact (default, bands gain 0, bypass) on all 8 channels, mono and stereo, odd blocks
    {
        ChannelEqBank b; b.prepare(sr);
        ChannelEqParams zero = boost(1000, 0.f);              // bell at 0 dB = identity
        b.setParams(2, zero);
        ChannelEqParams byp = boost(1000, 12.f); byp.bypass = true; b.setParams(4, byp);
        bool exact = true;
        for (int c = 0; c < 8; ++c) for (int ch = 1; ch <= 2; ++ch) {
            auto x = noise(5000, ch, 7 + c), y = x;
            runBlocks(b, c, y, ch, 37);
            if (std::memcmp(x.data(), y.data(), x.size() * 4) != 0) exact = false;
        }
        CHK(exact, "flat/bypass not bit-exact");
        std::printf("flat+bypass bit-exact on 8 channels (mono+stereo, block 37): %s\n", exact ? "yes" : "NO");
    }
    // channel 3 boost does not change channel 5 (and does change 3); interleaved calls
    {
        ChannelEqBank b; b.prepare(sr);
        b.setParams(3, boost(1000, 9.f));
        auto x3 = noise(8000, 2, 1), x5 = noise(8000, 2, 2), o3 = x3, o5 = x5;
        int frames = 8000;
        for (int i = 0; i < frames; i += 64) { b.process(3, o3.data() + (size_t)i * 2, 64, 2); b.process(5, o5.data() + (size_t)i * 2, 64, 2); }
        CHK(std::memcmp(x5.data(), o5.data(), x5.size() * 4) == 0, "ch5 changed");
        double e = 0, e0 = 0; for (size_t i = 0; i < x3.size(); ++i) { e += (double)o3[i] * o3[i]; e0 += (double)x3[i] * x3[i]; }
        CHK(e > e0 * 1.01, "ch3 not boosted");
        std::printf("ch3 +9 dB@1k: ch5 bit-exact unchanged; ch3 energy ratio %.3f\n", e / e0);
    }
    // steady boost gain check: sine at 1 kHz, +6 dB bell, expect ~ +6 dB
    {
        ChannelEqBank b; b.prepare(sr); b.setParams(0, boost(1000, 6.f, 1.f));
        const int N = (int)sr; std::vector<float> x(N);
        for (int i = 0; i < N; ++i) x[i] = 0.25f * (float)std::sin(2 * 3.14159265358979 * 1000 * i / sr);
        auto y = x; runBlocks(b, 0, y, 1, 128);
        double a = 0, o = 0; for (int i = N / 2; i < N; ++i) { a += (double)x[i] * x[i]; o += (double)y[i] * y[i]; }
        double db = 10 * std::log10(o / a);
        CHK(std::fabs(db - 6.0) < 0.2, "gain %.3f dB", db);
        std::printf("1 kHz sine +6 dB bell: measured %.3f dB\n", db);
    }
    // no click on change. Signal: 100 Hz sine. Channel starts at +12 dB low shelf (200 Hz), changes to -12 dB at a
    // sine PEAK (worst case for a coefficient jump). Metric: max sample step over the run vs the max step of the
    // loud steady state before the change (the biggest step legal sound has). Positive control: the same change
    // done as a hard coefficient switch with kept state (no crossfade) must be detected as a click.
    {
        const int N = (int)sr; const double per = sr / 100.0;
        const int sw = (int)(per * 30 + per / 4);   // near a peak
        auto shelf = [](float g) { ChannelEqParams p; p.bands[0].type = EqBandType::LowShelf; p.bands[0].enabled = true; p.bands[0].freqHz = 200; p.bands[0].gainDb = g; p.bands[0].q = 0.707f; return p; };
        std::vector<float> x(N);
        for (int i = 0; i < N; ++i) x[i] = 0.25f * (float)std::sin(2 * 3.14159265358979 * 100 * i / sr);
        ChannelEqBank ref; ref.prepare(sr); ref.setParams(0, shelf(12.f)); auto ry = x; runBlocks(ref, 0, ry, 1, 128);
        double refStep = 0; for (int i = sw - 2 * (int)per; i < sw; ++i) refStep = std::fmax(refStep, std::fabs((double)ry[i] - ry[i - 1]));
        ChannelEqBank b; b.prepare(sr); b.setParams(0, shelf(12.f));
        std::vector<float> y1(x.begin(), x.begin() + sw), y2(x.begin() + sw, x.end());
        runBlocks(b, 0, y1, 1, 100);
        b.setParams(0, shelf(-12.f));
        runBlocks(b, 0, y2, 1, 100);
        std::vector<float> all(y1); all.insert(all.end(), y2.begin(), y2.end());
        double step = 0; for (int i = 1; i < N; ++i) step = std::fmax(step, std::fabs((double)all[i] - all[i - 1]));
        CHK(step <= refStep * 1.05, "step %.5f > ref %.5f", step, refStep);
        // control: hard switch, state kept, no crossfade
        ez::micchain::ParametricEq hard; hard.prepare(sr); auto p1 = shelf(12.f), p2 = shelf(-12.f);
        for (int i = 0; i < 9; ++i) hard.bands[i] = p1.bands[i]; hard.enabled = true; hard.update();
        auto z = x; hard.process(z.data(), sw, 1);
        for (int i = 0; i < 9; ++i) hard.bands[i] = p2.bands[i]; hard.update();
        hard.process(z.data() + sw, N - sw, 1);
        double cstep = 0; for (int i = 1; i < N; ++i) cstep = std::fmax(cstep, std::fabs((double)z[i] - z[i - 1]));
        std::printf("click: steady loud ref step %.5f; crossfaded change max step %.5f (limit %.5f); hard-switch control %.5f\n", refStep, step, refStep * 1.05, cstep);
        CHK(cstep > refStep * 1.05, "control did not detect a click (%.5f)", cstep);
        // bypass off at the peak and back on later (boosted channel): no click
        ChannelEqBank b2; b2.prepare(sr); b2.setParams(1, shelf(12.f));
        std::vector<float> w = x;
        for (int i = 0; i < N; i += 97) {
            int n = std::min(97, N - i);
            if (i <= sw && sw < i + 97) b2.setBypass(1, true);
            if (i <= N * 3 / 4 && N * 3 / 4 < i + 97) b2.setBypass(1, false);
            b2.process(1, w.data() + i, n, 1);
        }
        double ws = 0; for (int i = 1; i < N; ++i) ws = std::fmax(ws, std::fabs((double)w[i] - w[i - 1]));
        CHK(ws <= refStep * 1.05, "bypass step %.5f", ws);
        std::printf("click: bypass off/on max step %.5f (limit %.5f)\n", ws, refStep * 1.05);
    }
    // finite output after rapid random changes (stability)
    {
        ChannelEqBank b; b.prepare(sr); auto x = noise(4096, 2, 9); bool fin = true; unsigned s = 5;
        for (int k = 0; k < 200; ++k) {
            s = s * 1664525u + 1013904223u; ChannelEqParams p = boost(20.f + (s >> 8) % 19000, (float)((int)((s >> 4) % 25) - 12), 0.1f + (s % 100) / 10.f);
            p.bands[1] = p.bands[0]; p.bands[1].type = EqBandType::HighShelf; b.setParams(6, p);
            auto y = x; runBlocks(b, 6, y, 2, 64); for (float v : y) if (!std::isfinite(v) || std::fabs(v) > 100.f) fin = false;
        }
        CHK(fin, "non-finite or huge");
        std::printf("200 random changes: all finite and bounded: %s\n", fin ? "yes" : "NO");
    }
}

static void testJson() {
    std::printf("== JSON\n");
    ChannelEqBank b; b.prepare(48000);
    b.setParams(0, boost(250, -4.5f, 0.9f));
    ChannelEqParams p = boost(8000, 7.25f, 2.f); p.bands[3].type = EqBandType::HighPass; p.bands[3].enabled = true; p.bands[3].freqHz = 80; p.bypass = true;
    b.setParams(7, p);
    std::string j = b.toJson();
    ChannelEqBank c; c.prepare(48000);
    CHK(c.setJson(j), "setJson failed");
    CHK(c.toJson() == j, "round trip text differs");
    for (int i = 0; i < 8; ++i) CHK(c.params(i) == b.params(i), "ch %d differs", i);
    std::printf("round trip: %zu bytes, text identical, 8 channels equal\n", j.size());
    // bad JSON
    const char* bad[] = { "", "{", "[1,2]", "garbage", "{\"channels\":", "{\"channels\":{\"0\":{\"bands\":[{\"gain\":}]}}}", "null", "{\"a\":1} trailing" };
    int ok = 0;
    for (const char* t : bad) {
        ChannelEqBankParams out; out.ch[3].bypass = true;
        bool r = channelEqFromJson(t, out);
        bool def = true; for (int i = 0; i < 8; ++i) if (out.ch[i] != ChannelEqParams{}) def = false;
        CHK(!r && def, "bad json '%s' r=%d def=%d", t, (int)r, (int)def);
        ok += (!r && def);
        ChannelEqBank d; d.setParams(1, boost(500, 3.f)); std::string before = d.toJson();
        CHK(!d.setJson(t) && d.toJson() == before, "bank changed by bad json");
    }
    std::string deep(40, '['); deep += std::string(40, ']');
    ChannelEqBankParams o2; CHK(!channelEqFromJson(deep, o2), "deep nesting accepted");
    std::string big(300 * 1024, ' '); big = "{" + big + "}";
    CHK(!channelEqFromJson(big, o2), "oversize accepted");
    std::printf("bad JSON: %d/%zu cases -> false + defaults, bank unchanged; deep + oversize refused\n", ok, sizeof(bad) / sizeof(bad[0]));
    // clamping, unknown keys, missing keys
    ChannelEqBankParams q;
    CHK(channelEqFromJson("{\"zzz\":1,\"channels\":{\"2\":{\"x\":1,\"bands\":[{\"type\":\"bell\",\"enabled\":true,\"freq\":99999,\"gain\":50,\"q\":0}]},\"9\":{},\"ab\":{}}}", q), "valid json refused");
    CHK(q.ch[2].bands[0].freqHz == 20000.f && q.ch[2].bands[0].gainDb == 12.f && q.ch[2].bands[0].q == 0.1f, "clamp %g %g %g", q.ch[2].bands[0].freqHz, q.ch[2].bands[0].gainDb, q.ch[2].bands[0].q);
    CHK(q.ch[0] == ChannelEqParams{}, "missing channel not default");
    std::printf("clamp: freq 99999->%g gain 50->%g q 0->%g; unknown keys/ids ignored\n", q.ch[2].bands[0].freqHz, q.ch[2].bands[0].gainDb, q.ch[2].bands[0].q);
}

inline int run() {
    g_fail = g_n = 0;
    ChannelEqBank eq;
    eq.prepare(48000);
    auto setting = boost(40.0f, 12.0f, 10.0f);
    eq.setParams(0, setting);
    float silence[256]{};
    eq.process(0, silence, 256, 1);
    float impulse = 1.0f;
    eq.process(0, &impulse, 1, 1);
    auto disabled = setting;
    disabled.bands[0].enabled = false;
    eq.setParams(0, disabled);
    eq.process(0, silence, 256, 1);
    std::memset(silence, 0, sizeof(silence));
    eq.setParams(0, setting);
    eq.process(0, silence, 256, 1);
    bool quiet = true;
    for (float sample : silence) quiet = quiet && sample == 0.0f;
    CHK(quiet, "re-enabled band leaked old filter state");
    testRate(48000.0);
    testRate(44100.0);
    testJson();
    std::printf("RESULT: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
#undef CHK
}
