// MicChainChecks.h - EZS-025 W1. The device-free MicChain checks, shared by
// tests/mic/test_micchain.cpp and `ezSound.exe --mixer micchain-check`.
// Header only. Never opens a device. Moved out of the test file, not copied.
#pragma once
#include "MicChain.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace ez { namespace micchain { namespace chk {

struct Tally {
    int pass = 0, fail = 0;
    void check(bool ok, const char* what, double v = 0.0) {
        if (ok) ++pass; else { ++fail; std::printf("  FAIL: %s (value %.6g)\n", what, v); }
    }
};
static constexpr double kPi = 3.14159265358979323846;

inline std::vector<float> sine(double fs, double f, double amp, int n, int ch = 1, double ph = 0.0) {
    std::vector<float> v(size_t(n) * ch);
    for (int i = 0; i < n; ++i) { float s = float(amp * std::sin(2 * kPi * f * i / fs + ph)); for (int c = 0; c < ch; ++c) v[size_t(i) * ch + c] = s; }
    return v;
}
inline std::vector<float> noise(int n, double amp, unsigned seed, int ch = 1) {
    std::mt19937 g(seed); std::uniform_real_distribution<float> d(-1.f, 1.f);
    std::vector<float> v(size_t(n) * ch); for (auto& x : v) x = float(amp) * d(g); return v;
}
inline double rmsDb(const std::vector<float>& v, size_t a, size_t b) {
    double s = 0; for (size_t i = a; i < b; ++i) s += double(v[i]) * v[i];
    s /= double(b - a); return 10.0 * std::log10(std::max(s, 1e-30));
}
inline void runBlocks(MicChain& c, std::vector<float>& v, int ch, size_t from, size_t to, int blk = 256) {
    for (size_t i = from; i < to; i += size_t(blk)) { size_t m = std::min(size_t(blk), to - i); c.process(v.data() + i * ch, int(m)); }
}
inline MicChainSettings allBypassed() { MicChainSettings s; for (auto& b : s.bypass) b = true; return s; }
inline bool sameSettings(MicChainSettings a, MicChainSettings b) {
    a.sanitize(); b.sanitize();
    return micChainToJson(a) == micChainToJson(b) && std::memcmp(a.order, b.order, sizeof a.order) == 0 && std::memcmp(a.bypass, b.bypass, sizeof a.bypass) == 0;
}
inline MicChainSettings busy() {   // every stage on, aggressive
    MicChainSettings s;
    for (auto& b : s.bypass) b = false;
    s.gainDb = 12.f;
    s.eq[0] = {EqBandType::HighPass, true, 80.f, 0.f, 0.707f};
    s.eq[1] = {EqBandType::Bell, true, 3000.f, 6.f, 1.f};
    s.eq[2] = {EqBandType::HighShelf, true, 8000.f, 4.f, 0.707f};
    s.gate.thresholdDb = -60.f;
    s.supp.amountPct = 50.f;
    s.comp.thresholdDb = -20.f; s.comp.ratio = 4.f; s.comp.makeupDb = 6.f;
    s.deess.amountPct = 60.f; s.exc.amountPct = 50.f;
    s.limiter.ceilingDb = -1.f;
    return s;
}

// Bypass bit-exact, stage order, JSON round trip + bad JSON, no click on live
// changes (with its positive control), limiter ceiling (with its positive control).
inline void deviceFree(double fs, Tally& T) {
    auto check = [&T](bool ok, const char* what, double v = 0.0) { T.check(ok, what, v); };
    const int N = int(fs * 2);
    // 1. all bypassed = passthrough, bit exact, latency 0, odd block sizes, stereo
    {
        MicChain c; c.setSettings(allBypassed()); c.prepare(fs, 512, 2);
        auto in = noise(N, 0.5, 1, 2); auto out = in;
        const int blocks[] = {1, 7, 63, 64, 65, 100, 256, 1000};
        size_t pos = 0; int bi = 0;
        while (pos < size_t(N)) { size_t m = std::min(size_t(blocks[bi++ % 8]), size_t(N) - pos); c.process(out.data() + pos * 2, int(m)); pos += m; }
        double e = 0; for (size_t i = 0; i < in.size(); ++i) e += double(out[i] - in[i]) * (out[i] - in[i]);
        const double errDb = 10 * std::log10(std::max(e / double(in.size()), 1e-30));
        std::printf("  all-bypassed error %.1f dB, latency %d\n", errDb, c.latency());
        check(errDb < -100.0, "all bypassed passthrough < -100 dB", errDb);
        check(std::memcmp(in.data(), out.data(), in.size() * 4) == 0, "all bypassed bit-exact");
        check(c.latency() == 0, "latency 0 when all bypassed", c.latency());
    }
    // 2. order honoured: gate->comp differs from comp->gate
    {
        auto make = [&](bool gateFirst) {
            MicChainSettings s = allBypassed();
            s.bypass[int(Stage::Gate)] = false; s.bypass[int(Stage::Compressor)] = false;
            s.gate.thresholdDb = -40.f; s.gate.ratio = 10.f; s.gate.attackMs = 1.f; s.gate.releaseMs = 20.f; s.gate.holdMs = 0.f; s.gate.floorDb = -80.f;
            s.comp.thresholdDb = -50.f; s.comp.ratio = 2.f; s.comp.makeupDb = 12.f; s.comp.attackMs = 1.f; s.comp.releaseMs = 20.f;
            if (!gateFirst) { s.order[2] = Stage::Compressor; s.order[4] = Stage::Gate; }
            return s;
        };
        auto in = sine(fs, 500, 0.0056, N);   // about -45 dBFS peak
        double lv[2];
        for (int k = 0; k < 2; ++k) {
            MicChain c; c.setSettings(make(k == 0)); c.prepare(fs, 512, 1);
            auto out = in; runBlocks(c, out, 1, 0, size_t(N));
            lv[k] = rmsDb(out, size_t(N) / 2, size_t(N));
        }
        std::printf("  gate->comp %.1f dB, comp->gate %.1f dB\n", lv[0], lv[1]);
        check(std::fabs(lv[0] - lv[1]) > 20.0, "order changes the measured result by > 20 dB", std::fabs(lv[0] - lv[1]));
        check(lv[1] > lv[0], "comp->gate (boost then gate open) louder than gate->comp");
    }

    // 3. JSON round trip, bad JSON, unknown/missing keys, clamp
    {
        MicChainSettings s = busy();
        s.order[0] = Stage::Compressor; s.order[4] = Stage::Gain; s.bypass[int(Stage::Gate)] = true;
        s.eq[3] = {EqBandType::Notch, false, 1234.5f, 0.f, 4.f}; s.supp.style = SuppressorStyle::Snapshot; s.supp.adaptMs = 777.f;
        s.limiter.lookaheadMs = 3.5f; s.gate.holdMs = 123.f; s.deess.freqHz = 7123.f;
        const std::string j = micChainToJson(s);
        MicChainSettings r; const bool ok = micChainFromJson(j, r);
        check(ok, "round trip parses");
        check(sameSettings(s, r), "round trip equal (all fields)");
        check(micChainToJson(r) == j, "round trip text identical");
        check(r.order[0] == Stage::Compressor && r.order[4] == Stage::Gain, "order survives");
        check(r.supp.style == SuppressorStyle::Snapshot && r.eq[3].type == EqBandType::Notch && r.eq[3].q == 4.f && r.supp.adaptMs == 777.f, "enum + float fields survive");
        MicChain a, b; a.setSettings(s); b.setSettingsJson(a.toJson());
        check(sameSettings(a.settings(), b.settings()), "MicChain toJson/setSettingsJson equal");
        std::printf("  json size %zu bytes\n", j.size());

        const MicChainSettings def; const std::string defJ = micChainToJson(def);
        std::vector<std::string> bad = {"", " ", "{", "}", "[1,2", "null", "42", "\"x\"", "{\"a\":}", "{\"stages\":{\"gain\":{\"gainDb\":1,}}}",
                                        "{'a':1}", "{\"a\":1} trailing", "\xff\xfe\x00", std::string(100000, '['), std::string(5000, '{') };
        for (size_t i = 0; i < bad.size(); ++i) {
            MicChainSettings o = busy(); const bool k = micChainFromJson(bad[i], o);
            check(!k && micChainToJson(o) == defJ, "bad JSON returns false + defaults");
            MicChain cc; cc.prepare(fs, 512, 1); cc.setSettingsJson(bad[i]);
            auto buf = sine(fs, 440, 0.2, 512); cc.process(buf.data(), 512);
            for (float v : buf) if (!std::isfinite(v)) { check(false, "finite after bad JSON"); break; }
        }
        // fuzz: flip bytes in a valid document
        std::mt19937 g(7); int crashes = 0;
        for (int t = 0; t < 400; ++t) {
            std::string m = j; for (int f = 0; f < 1 + t % 6; ++f) m[g() % m.size()] = char(g() & 0x7f);
            MicChainSettings o; micChainFromJson(m, o);
            MicChainSettings o2; if (!micChainFromJson(micChainToJson(o), o2) || !sameSettings(o, o2)) ++crashes;
        }
        check(crashes == 0, "fuzz: every result is valid and re-serialises", crashes);

        MicChainSettings o;
        check(micChainFromJson("{}", o) && micChainToJson(o) == defJ, "missing keys = defaults");
        check(micChainFromJson("{\"zzz\":[1,{\"q\":null}],\"stages\":{\"gain\":{\"gainDb\":6,\"mystery\":1},\"alien\":{}}}", o) && o.gainDb == 6.f, "unknown keys ignored, known key kept");
        check(micChainFromJson("{\"stages\":{\"gain\":{\"gainDb\":999},\"gate\":{\"thresholdDb\":-1e999},\"compressor\":{\"ratio\":99},\"eq\":{\"bands\":[{\"q\":-5,\"type\":\"bell\"}]}}}", o)
              && o.gainDb == 40.f && o.gate.thresholdDb == -90.f && o.comp.ratio == 16.f && o.eq[0].q == 0.1f, "values clamped");
        check(micChainFromJson("{\"stages\":{\"gain\":{\"gainDb\":\"loud\"}}}", o) && o.gainDb == 0.f, "wrong type ignored");
        check(micChainFromJson("{\"order\":[\"gain\",\"gain\",\"eq\",\"gate\",\"suppressor\",\"compressor\",\"deesser\"]}", o) && o.order[1] == Stage::EQ, "duplicate order repaired to default");
        check(micChainFromJson("{\"order\":[\"limiter\",\"eq\",\"gate\",\"suppressor\",\"compressor\",\"deesser\",\"exciter\"]}", o) && o.order[0] == Stage::Gain, "limiter in order list rejected");
    }

    // 4. no click on live parameter changes
    {
        struct Case { const char* name; MicChainSettings a, b; double amp; };
        std::vector<Case> cases;
        { MicChainSettings a; a.limiter.ceilingDb = 0.f; a.bypass[int(Stage::Limiter)] = true; MicChainSettings b = a; b.gainDb = 6.f; cases.push_back({"gain 0 -> +6 dB", a, b, 0.3}); }
        { MicChainSettings a = allBypassed(); a.bypass[int(Stage::Gain)] = false; MicChainSettings b = a; b.bypass[int(Stage::EQ)] = false; b.eq[0] = {EqBandType::Bell, true, 1000.f, 12.f, 1.f}; cases.push_back({"EQ bell 1 kHz +12 dB switched on", a, b, 0.1}); }
        { MicChainSettings a = allBypassed(); a.bypass[int(Stage::Compressor)] = false; a.comp.thresholdDb = -6.f; a.comp.ratio = 4.f;
          MicChainSettings b = a; b.comp.thresholdDb = -30.f; b.comp.ratio = 8.f; cases.push_back({"compressor threshold -6 -> -30, ratio 4 -> 8", a, b, 0.5}); }
        { MicChainSettings a = allBypassed(); MicChainSettings b = a; b.bypass[int(Stage::Compressor)] = false; b.comp.thresholdDb = -30.f; b.comp.ratio = 8.f; b.comp.makeupDb = 6.f;
          cases.push_back({"compressor switched on (makeup +6)", a, b, 0.3}); }
        { MicChainSettings a = allBypassed(); a.bypass[int(Stage::Limiter)] = false; MicChainSettings b = a; b.limiter.ceilingDb = -12.f; cases.push_back({"limiter ceiling -1 -> -12", a, b, 0.7}); }
        const size_t switchAt = 256 * 94;   // block boundary, away from a zero crossing
        for (auto& cs : cases) {
            MicChain c; c.setSettings(cs.a); c.prepare(fs, 512, 1);
            auto v = sine(fs, 1000, cs.amp, N);
            runBlocks(c, v, 1, 0, switchAt); c.setSettings(cs.b); runBlocks(c, v, 1, switchAt, size_t(N));
            double mj = 0, mx = 0;
            for (size_t i = 3000; i < size_t(N); ++i) { mj = std::max(mj, double(std::fabs(v[i] - v[i - 1]))); mx = std::max(mx, double(std::fabs(v[i]))); }
            const double bound = 1.25 * 2 * kPi * 1000.0 / fs * mx + 1e-4;
            std::printf("  %-44s max jump %.4f  bound %.4f\n", cs.name, mj, bound);
            check(mj <= bound, cs.name, mj);
        }
        // positive control: smoothing off must click on the +12 dB gain step
        {
            MicChainSettings a; a.bypass[int(Stage::Limiter)] = true; MicChainSettings b = a; b.gainDb = 12.f;
            MicChain c; c.setSmoothing(false); c.setSettings(a); c.prepare(fs, 512, 1);
            auto v = sine(fs, 1000, 0.3, N);
            runBlocks(c, v, 1, 0, switchAt); c.setSettings(b); runBlocks(c, v, 1, switchAt, size_t(N));
            double mj = 0, mx = 0;
            for (size_t i = 3000; i < size_t(N); ++i) { mj = std::max(mj, double(std::fabs(v[i] - v[i - 1]))); mx = std::max(mx, double(std::fabs(v[i]))); }
            const double bound = 1.25 * 2 * kPi * 1000.0 / fs * mx + 1e-4;
            std::printf("  CONTROL smoothing off, gain +12 dB: jump %.4f vs bound %.4f\n", mj, bound);
            check(mj > bound, "positive control: unsmoothed gain step is detected as a click", mj);
        }
    }

    // 5. limiter ceiling holds with all stages on and +12 dB input
    for (int ch = 1; ch <= 2; ++ch) {
        MicChainSettings s = busy();
        MicChain c; c.setSettings(s); c.prepare(fs, 512, ch);
        const int M = int(fs * 4);
        auto a = sine(fs, 200, 0.4, M, ch), b = sine(fs, 3000, 0.3, M, ch, 0.7), n2 = noise(M, 0.2, 5, ch);
        std::vector<float> in(a.size()); for (size_t i = 0; i < in.size(); ++i) in[i] = a[i] + b[i] + n2[i];
        auto out = in; runBlocks(c, out, ch, 0, size_t(M));
        double pk = 0; bool fin = true;
        for (float v : out) { pk = std::max(pk, double(std::fabs(v))); if (!std::isfinite(v)) fin = false; }
        const double ceil = std::pow(10.0, -1.0 / 20.0);
        std::printf("  ch=%d all stages on +12 dB: peak %.5f (ceiling %.5f), latency %d\n", ch, pk, ceil, c.latency());
        check(fin, "output finite");
        check(pk <= ceil + 1e-6, "limiter ceiling holds, all stages on", pk);
        check(pk > 0.5, "signal not silent (limiter engaged on real level)", pk);
        MicChainSettings s2 = s; s2.bypass[int(Stage::Limiter)] = true;
        MicChain c2; c2.setSettings(s2); c2.prepare(fs, 512, ch);
        auto out2 = in; runBlocks(c2, out2, ch, 0, size_t(M));
        double pk2 = 0; for (float v : out2) pk2 = std::max(pk2, double(std::fabs(v)));
        check(pk2 > 1.0, "positive control: without limiter the same signal exceeds 1.0", pk2);
    }

}

}}} // namespace ez::micchain::chk
