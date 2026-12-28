// MicSuppress.h - licence-safe noise suppressor (EZS-025 P4). Header-only, no JUCE, no third-party code.
// Own spectral-subtraction / spectral-gate: STFT (N=512, hop=128, sqrt-Hann, own radix-2 FFT),
// minimum-statistics noise floor, over-subtraction with a floor, time + frequency gain smoothing.
// Latency: exactly kFrame (512) samples. Amount 0 reconstructs the delayed input (error ~ -140 dB).
// update() after editing public fields (clamps them). Not thread safe during process().
#pragma once
#include "MicChainSpec.h"
#include <vector>
#include <cmath>
#include <cstring>
#include <algorithm>
namespace ez::micchain {

class NoiseSuppressor {
public:
    static constexpr int kFrame = 512, kHop = 128, kBins = kFrame / 2 + 1, kSubs = 8;
    bool enabled = false;
    float amountPct = 0.f;
    SuppressorStyle style = SuppressorStyle::Adaptive;
    float sensitivityDb = kSuppDefaultSensitivityDb;
    float adaptMs = kSuppDefaultAdaptMs;

    NoiseSuppressor() { buildTables(); }
    void prepare(double sampleRate, int channels = 1) {
        sr_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
        chans_ = std::clamp(channels, 1, kMaxChannels);
        st_.assign(size_t(chans_), Chan());
        update();
        for (auto& c : st_) initChan(c);
    }
    void reset() { for (auto& c : st_) initChan(c); }
    int latencySamples() const { return kFrame; }
    // clamps public fields and derives internals
    void update() {
        amountPct = kSuppAmountPct.clamp(amountPct);
        sensitivityDb = kSuppSensitivityDb.clamp(sensitivityDb);
        adaptMs = kSuppAdaptMs.clamp(adaptMs);
        int si = int(style); if (si < 0 || si > 2) style = SuppressorStyle::Adaptive;
        s_ = amountPct / 100.0;
        overSub_ = 1.0 + 2.0 * s_;
        floorPow_ = std::pow(10.0, -(double(kSuppMaxReductionDb) * s_) / 10.0);
        nFloor_ = std::pow(10.0, double(sensitivityDb) / 10.0);
        const double ms = (style == SuppressorStyle::Instant) ? 100.0 : double(adaptMs);
        winMs_ = ms;
        subFrames_ = std::max(1, int(std::lround(ms * 0.001 * sr_ / kHop / kSubs)));
    }
    // Snapshot style: noise profile is the mean power between begin and end; then frozen.
    void beginSnapshot() { for (auto& c : st_) { std::fill(c.snap.begin(), c.snap.end(), 0.0); c.snapN = 0; } learning_ = true; }
    void endSnapshot() {
        for (auto& c : st_) if (c.snapN > 0) { for (auto& v : c.snap) v /= double(c.snapN); c.snapValid = true; }
        learning_ = false;
    }
    // interleaved float buffer, in place. channels must equal prepare() channels or be smaller.
    void process(float* buf, int frames, int channels) {
        if (!buf || frames <= 0 || channels < 1 || channels > chans_) return;
        for (int f = 0; f < frames; ++f)
            for (int ch = 0; ch < channels; ++ch) {
                float& x = buf[size_t(f) * channels + ch];
                double in = std::isfinite(x) ? double(x) : 0.0;
                double y = tick(st_[size_t(ch)], in);
                float o = float(y);
                x = (std::fabs(o) < 1e-30f) ? 0.f : o;
            }
    }

private:
    struct Chan {
        std::vector<double> inRing, outRing, re, im, ps, cur, gPrev, g, noise, snap;
        std::vector<std::vector<double>> subs;
        int pos = 0, hopCnt = 0, subIdx = 0, subCnt = 0, subFill = 0;
        long snapN = 0; bool snapValid = false, primed = false;
    };
    double winMs_ = 1000.0, sr_ = 48000.0, s_ = 0, overSub_ = 1, floorPow_ = 1, nFloor_ = 1e-10;
    int chans_ = 1, subFrames_ = 1; bool learning_ = false;
    std::vector<Chan> st_;
    std::vector<double> win_, cosT_, sinT_; std::vector<int> rev_;

    void buildTables() {
        const double pi = 3.14159265358979323846;
        win_.resize(kFrame); cosT_.resize(kFrame / 2); sinT_.resize(kFrame / 2); rev_.resize(kFrame);
        for (int i = 0; i < kFrame; ++i) win_[size_t(i)] = std::sqrt(0.5 * (1.0 - std::cos(2.0 * pi * i / kFrame)));
        for (int i = 0; i < kFrame / 2; ++i) { cosT_[size_t(i)] = std::cos(2.0 * pi * i / kFrame); sinT_[size_t(i)] = -std::sin(2.0 * pi * i / kFrame); }
        int bits = 0; while ((1 << bits) < kFrame) ++bits;
        for (int i = 0; i < kFrame; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev_[size_t(i)] = r; }
    }
    void initChan(Chan& c) {
        c.inRing.assign(kFrame, 0.0); c.outRing.assign(kFrame, 0.0); c.re.assign(kFrame, 0.0); c.im.assign(kFrame, 0.0);
        c.ps.assign(kBins, 0.0); c.cur.assign(kBins, 1e300); c.gPrev.assign(kBins, 1.0); c.g.assign(kBins, 1.0);
        c.noise.assign(kBins, nFloor_); c.snap.assign(kBins, 0.0);
        c.subs.assign(kSubs, std::vector<double>(kBins, 1e300));
        c.pos = c.hopCnt = c.subIdx = c.subCnt = c.subFill = 0; c.snapN = 0; c.snapValid = false; c.primed = false;
    }
    // in-place radix-2 FFT; inverse = conjugate trick done by caller
    void fft(std::vector<double>& re, std::vector<double>& im) const {
        for (int i = 0; i < kFrame; ++i) { int j = rev_[size_t(i)]; if (j > i) { std::swap(re[size_t(i)], re[size_t(j)]); std::swap(im[size_t(i)], im[size_t(j)]); } }
        for (int len = 2; len <= kFrame; len <<= 1) {
            const int half = len / 2, step = kFrame / len;
            for (int i = 0; i < kFrame; i += len)
                for (int k = 0; k < half; ++k) {
                    const double wr = cosT_[size_t(k * step)], wi = sinT_[size_t(k * step)];
                    const size_t a = size_t(i + k), b = size_t(i + k + half);
                    const double tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                }
        }
    }
    double tick(Chan& c, double x) {
        c.inRing[size_t(c.pos)] = x;
        double y = c.outRing[size_t(c.pos)];
        c.outRing[size_t(c.pos)] = 0.0;
        c.pos = (c.pos + 1) % kFrame;
        if (++c.hopCnt == kHop) { c.hopCnt = 0; frame(c); }
        return y;
    }
    void frame(Chan& c) {
        const double norm = 1.0 / (0.5 * kFrame);   // sum(w^2) = N/2: white noise of power s2 gives bin power s2
        for (int i = 0; i < kFrame; ++i) { c.re[size_t(i)] = c.inRing[size_t((c.pos + i) % kFrame)] * win_[size_t(i)]; c.im[size_t(i)] = 0.0; }
        fft(c.re, c.im);
        // power, smoothing, noise tracking
        const double a = 0.7;
        const bool first = !c.primed;
        for (int k = 0; k < kBins; ++k) {
            const double p = (c.re[size_t(k)] * c.re[size_t(k)] + c.im[size_t(k)] * c.im[size_t(k)]) * norm;
            c.ps[size_t(k)] = first ? p : a * c.ps[size_t(k)] + (1.0 - a) * p;
            if (c.cur[size_t(k)] > c.ps[size_t(k)]) c.cur[size_t(k)] = c.ps[size_t(k)];
            if (learning_) c.snap[size_t(k)] += p;
        }
        c.primed = true;
        if (learning_) ++c.snapN;
        if (++c.subCnt >= subFrames_) {
            c.subs[size_t(c.subIdx)] = c.cur; c.subIdx = (c.subIdx + 1) % kSubs; c.subFill = std::min(c.subFill + 1, kSubs);
            std::fill(c.cur.begin(), c.cur.end(), 1e300); c.subCnt = 0;
        }
        // a smoothed minimum under-reads the mean of noise, more so over a longer window: 2.0 at 100 ms, 3.5 at 1 s, 4.5 at 5 s (tuned in test)
        const double bias = 2.0 + 1.5 * std::log10(std::max(1.0, winMs_ / 100.0));
        for (int k = 0; k < kBins; ++k) {
            double n;
            if (style == SuppressorStyle::Snapshot) n = c.snapValid ? c.snap[size_t(k)] : 0.0;
            else {
                n = c.cur[size_t(k)];
                for (int s = 0; s < c.subFill; ++s) n = std::min(n, c.subs[size_t(s)][size_t(k)]);
                n *= bias;
            }
            c.noise[size_t(k)] = std::max(n, nFloor_);
        }
        // gain: power spectral subtraction with floor, then time smoothing
        for (int k = 0; k < kBins; ++k) {
            const double p = std::max(c.ps[size_t(k)], 1e-30);
            double gp = 1.0 - overSub_ * c.noise[size_t(k)] / p;
            gp = std::clamp(gp, floorPow_, 1.0);
            double g = std::sqrt(gp), gpv = c.gPrev[size_t(k)];
            g = (g > gpv) ? gpv + (g - gpv) * 0.8 : gpv + (g - gpv) * 0.3;   // fast open, slower close
            c.gPrev[size_t(k)] = g; c.g[size_t(k)] = g;
        }
        // frequency smoothing (3 tap), never above 1
        for (int k = 0; k < kBins; ++k) {
            const double l = c.g[size_t(k > 0 ? k - 1 : 0)], r = c.g[size_t(k < kBins - 1 ? k + 1 : kBins - 1)];
            const double gs = 0.25 * l + 0.5 * c.g[size_t(k)] + 0.25 * r;
            c.re[size_t(k)] *= gs; c.im[size_t(k)] *= gs;
            if (k > 0 && k < kBins - 1) { c.re[size_t(kFrame - k)] *= gs; c.im[size_t(kFrame - k)] *= gs; }
        }
        // inverse FFT via conjugation
        for (int i = 0; i < kFrame; ++i) c.im[size_t(i)] = -c.im[size_t(i)];
        fft(c.re, c.im);
        const double sc = 0.5 / kFrame;   // 1/N inverse, 0.5 = sum of hann at hop N/4 is 2
        for (int i = 0; i < kFrame; ++i) c.outRing[size_t((c.pos + i) % kFrame)] += c.re[size_t(i)] * win_[size_t(i)] * sc;
    }
};

}  // namespace ez::micchain
