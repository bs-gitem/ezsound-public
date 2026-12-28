#pragma once
#include "MeterModel.h"
#include <cstdio>
#include <vector>
#include <cmath>

namespace ez::meterchecks {
using namespace ezmix;
static int fails = 0, checks = 0;
static void chk(bool ok, const char* name, double v) { ++checks; if (!ok) ++fails; std::printf("%s %s = %.4f\n", ok ? "PASS" : "FAIL", name, v); }
static std::vector<float> sine(int n, int sr = 48000, double hz = 1000.0, double amp = 1.0) {
    std::vector<float> v(n);
    for (int i = 0; i < n; ++i) v[i] = (float)(amp * std::sin(2.0 * 3.14159265358979323846 * hz * i / sr + 3.14159265358979323846 / 2.0)); // cos: sample 0 = 1.0
    return v;
}
static void feedBlocks(MeterModel& m, const std::vector<float>& s, int B) {
    for (size_t i = 0; i < s.size(); i += B) { size_t n = std::min((size_t)B, s.size() - i); m.feedMono(0, s.data() + i, n); }
}
inline int run() {
    fails = checks = 0;
    // sine: 4800 samples = exactly 100 cycles of 1 kHz at 48 kHz
    { MeterModel m; auto s = sine(4800); feedBlocks(m, s, 480); m.tick(0.1f); auto r = m.read(0);
      chk(std::fabs(r.peakDb) < 0.05, "sine peak dB", r.peakDb);
      chk(std::fabs(r.rmsDb + 3.01) < 0.05, "sine rms dB", r.rmsDb); }
    // fall rate over 2 s
    { MeterModel m; auto s = sine(480); feedBlocks(m, s, 480); m.tick(1.0f / 60);
      float p0 = m.read(0).peakDb; for (int i = 0; i < 120; ++i) m.tick(1.0f / 60);
      float drop = p0 - m.read(0).peakDb; chk(std::fabs(drop - 23.52) < 0.1, "fall dB over 2s (11.76*2=23.52)", drop);
      chk(std::fabs(drop / 2.0 - 11.76) < 0.1, "fall dB/s", drop / 2.0); }
    // hold time
    { MeterModel m; auto s = sine(480); feedBlocks(m, s, 480); m.tick(1.0f / 60);
      for (int i = 0; i < 54; ++i) m.tick(1.0f / 60);            // ~0.9 s later
      chk(m.read(0).holdDb > -0.05f, "hold at 0.9 s still 0", m.read(0).holdDb);
      for (int i = 0; i < 66; ++i) m.tick(1.0f / 60);            // ~2.0 s total
      float h = m.read(0).holdDb; chk(h < -0.5f && h > -20.0f, "hold released after 1 s (falling)", h);
      chk(m.read(0).peakDb <= h + 0.001f, "hold >= peak", h - m.read(0).peakDb); }
    // clip flag
    { MeterModel m; std::vector<float> a(100, 0.5f); m.feedMono(0, a.data(), 100); m.tick(0.02f); chk(!m.read(0).clip, "no clip at 0.5", 0);
      std::vector<float> b(100, 1.0f); m.feedMono(0, b.data(), 100); m.tick(0.02f); chk(m.read(0).clip, "clip at >= 0 dBFS", 1);
      for (int i = 0; i < 300; ++i) m.tick(0.02f); chk(m.read(0).clip, "clip latched", 1);
      m.clearClip(0); chk(!m.read(0).clip, "clip cleared", 0); }
    // silence floor, NaN/inf inputs
    { MeterModel m; auto s = sine(480); feedBlocks(m, s, 480); m.tick(0.016f);
      for (int i = 0; i < 2000; ++i) m.tick(0.016f);
      auto r = m.read(0); chk(r.peakDb == kMeterFloorDb && r.rmsDb == kMeterFloorDb && r.holdDb == kMeterFloorDb, "silence reaches floor", r.peakDb);
      for (int i = 0; i < 2000; ++i) m.tick(0.016f); r = m.read(0);
      chk(std::isfinite(r.peakDb) && r.peakDb == kMeterFloorDb, "stays at floor, finite", r.peakDb);
      float bad[4] = {NAN, INFINITY, -INFINITY, 0.0f}; m.feedMono(0, bad, 4); m.tick(0.016f); r = m.read(0);
      chk(std::isfinite(r.peakDb) && std::isfinite(r.rmsDb) && std::isfinite(r.holdDb), "NaN/inf input stays finite", r.peakDb);
      MeterModel z; float zeros[64] = {}; z.feedMono(0, zeros, 64); z.tick(0.016f); chk(z.read(0).peakDb == kMeterFloorDb && z.read(0).rmsDb == kMeterFloorDb, "digital zero = floor", z.read(0).rmsDb); }
    // block size independence (tick every 100 ms)
    { const int Bs[3] = {32, 480, 2048}; float pk[3], rm[3], hd[3];
      for (int k = 0; k < 3; ++k) { MeterModel m; auto s = sine(4800, 48000, 997.0, 0.7);
        for (int t = 0; t < 10; ++t) { feedBlocks(m, s, Bs[k]); m.tick(0.1f); }
        auto q = sine(4800, 48000, 997.0, 0.1); for (int t = 0; t < 5; ++t) { feedBlocks(m, q, Bs[k]); m.tick(0.1f); }
        auto r = m.read(0); pk[k] = r.peakDb; rm[k] = r.rmsDb; hd[k] = r.holdDb; }
      chk(pk[0] == pk[1] && pk[1] == pk[2], "peak equal for 32/480/2048", pk[0]);
      chk(std::fabs(rm[0] - rm[1]) < 1e-4 && std::fabs(rm[1] - rm[2]) < 1e-4, "rms equal for 32/480/2048", rm[0]);
      chk(hd[0] == hd[1] && hd[1] == hd[2], "hold equal for 32/480/2048", hd[0]); }
    // interleaved stereo, channels independent
    { MeterModel m; std::vector<float> st(960); for (int i = 0; i < 480; ++i) { st[2*i] = 1.0f; st[2*i+1] = 0.1f; }
      m.feed(st.data(), 480, 2); m.tick(0.01f);
      chk(std::fabs(m.read(0).peakDb) < 0.01 && std::fabs(m.read(1).peakDb + 20.0) < 0.01, "stereo L=0 R=-20 dB", m.read(1).peakDb); }
    std::printf("checks=%d failed=%d\n", checks, fails);
    return fails ? 1 : 0;
}
}
