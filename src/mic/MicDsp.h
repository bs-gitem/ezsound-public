// MicDsp.h - pure mic-chain DSP: NoiseGate, Compressor, Limiter (EZS-025 P2).
// Header-only, no JUCE, no heap, no device calls. Interleaved float buffers.
// Usage: stage.prepare(sampleRate); stage.setParams(p); stage.process(buf, frames, channels);
// A stage with enabled=false returns at once and leaves the buffer bit-exact.
// channels outside 1..kMaxChannels: process() does nothing.
// Control calls (prepare/setParams/reset) are NOT thread-safe against process().
#pragma once
#include "MicChainSpec.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace ez::micchain {
namespace detail {

inline float flushDenorm(float v) { return (std::fabs(v) < 1e-20f) ? 0.f : v; }
inline double flushDenorm(double v) { return (std::fabs(v) < 1e-30) ? 0. : v; }

// One-pole coefficient for a time constant in ms. ms <= 0 gives 0 (instant).
inline float timeCoef(float ms, double sr) {
    if (ms <= 0.f || sr <= 0.0) return 0.f;
    return static_cast<float>(std::exp(-1.0 / (static_cast<double>(ms) * 0.001 * sr)));
}
inline float toDb(float lin) { return 20.f * std::log10(std::max(lin, 1e-9f)); }
inline float fromDb(float db) { return std::pow(10.f, db * 0.05f); }

inline float framePeak(const float* f, int channels) {
    float p = 0.f;
    for (int c = 0; c < channels; ++c) p = std::max(p, std::fabs(f[c]));
    return p;
}
inline bool validChannels(int channels) { return channels >= 1 && channels <= kMaxChannels; }

// Peak envelope follower: instant attack, exponential release (linked across channels by the caller).
struct PeakEnv {
    float v = 0.f;
    void reset() { v = 0.f; }
    float tick(float x, float relCoef) {
        v = (x > v) ? x : x + relCoef * (v - x);
        v = flushDenorm(v);
        return v;
    }
};

}  // namespace detail

// ------------------------------------------------------------------ NoiseGate
// Downward expander with hysteresis and hold (hysteresis/hold are EZ BETTER items).
// Open at level >= threshold, close at level < threshold - hysteresis after hold.
// Closed gain (dB) = max(floor, -(threshold - level) * (ratio - 1)).
struct GateParams {
    bool  enabled = false;
    float thresholdDb = -45.f;
    float ratio = 10.f;
    float attackMs = 5.f;
    float releaseMs = 100.f;
    float hysteresisDb = 4.f;
    float holdMs = 100.f;
    float floorDb = -80.f;
};

class NoiseGate {
public:
    void prepare(double sampleRate) { sr_ = sampleRate > 0 ? sampleRate : 48000.0; reset(); recalc(); }
    void setParams(const GateParams& p) {
        p_.enabled = p.enabled;
        p_.thresholdDb = kGateThresholdDb.clamp(p.thresholdDb);
        p_.ratio = kGateRatio.clamp(p.ratio);
        p_.attackMs = kGateAttackMs.clamp(p.attackMs);
        p_.releaseMs = kGateReleaseMs.clamp(p.releaseMs);
        p_.hysteresisDb = kGateHysteresisDb.clamp(p.hysteresisDb);
        p_.holdMs = kGateHoldMs.clamp(p.holdMs);
        p_.floorDb = kGateFloorDb.clamp(p.floorDb);
        recalc();
    }
    const GateParams& params() const { return p_; }
    void reset() { env_.reset(); gainDb_ = 0.f; open_ = true; hold_ = 0; }

    void process(float* buf, int n, int channels) {
        if (!p_.enabled || !buf || n <= 0 || !detail::validChannels(channels)) return;
        for (int i = 0; i < n; ++i) {
            float* f = buf + static_cast<size_t>(i) * channels;
            const float lvl = detail::toDb(env_.tick(detail::framePeak(f, channels), detRel_));
            if (lvl >= p_.thresholdDb) { open_ = true; hold_ = holdSamples_; }
            else if (open_ && lvl < p_.thresholdDb - p_.hysteresisDb) {
                if (hold_ > 0) --hold_; else open_ = false;
            }
            float target = 0.f;
            if (!open_) target = std::max(p_.floorDb, -(p_.thresholdDb - lvl) * (p_.ratio - 1.f));
            const float c = (target > gainDb_) ? atk_ : rel_;
            gainDb_ = detail::flushDenorm(target + c * (gainDb_ - target));
            if (gainDb_ > -0.0001f && target == 0.f) gainDb_ = 0.f;
            const float g = detail::fromDb(gainDb_);
            for (int c2 = 0; c2 < channels; ++c2) f[c2] *= g;
        }
    }
private:
    void recalc() {
        atk_ = detail::timeCoef(p_.attackMs, sr_);
        rel_ = detail::timeCoef(p_.releaseMs, sr_);
        detRel_ = detail::timeCoef(5.f, sr_);
        holdSamples_ = static_cast<int>(p_.holdMs * 0.001 * sr_);
    }
    GateParams p_{};
    double sr_ = 48000.0;
    detail::PeakEnv env_;
    float gainDb_ = 0.f, atk_ = 0.f, rel_ = 0.f, detRel_ = 0.f;
    bool open_ = true;
    int hold_ = 0, holdSamples_ = 0;
};

// ------------------------------------------------------------------ Compressor
// Feed-forward peak compressor, linked channels, gain-reduction smoothing in dB.
// Optional soft knee (EZ BETTER item; kneeDb = 0 is a hard knee like reference).
struct CompParams {
    bool  enabled = false;
    float thresholdDb = -18.f;
    float ratio = 3.f;
    float attackMs = 10.f;
    float releaseMs = 100.f;
    float makeupDb = 0.f;
    float kneeDb = 0.f;
};

class Compressor {
public:
    void prepare(double sampleRate) { sr_ = sampleRate > 0 ? sampleRate : 48000.0; reset(); recalc(); }
    void setParams(const CompParams& p) {
        p_.enabled = p.enabled;
        p_.thresholdDb = kCompThresholdDb.clamp(p.thresholdDb);
        p_.ratio = kCompRatio.clamp(p.ratio);
        p_.attackMs = kCompAttackMs.clamp(p.attackMs);
        p_.releaseMs = kCompReleaseMs.clamp(p.releaseMs);
        p_.makeupDb = kCompMakeupDb.clamp(p.makeupDb);
        p_.kneeDb = kCompKneeDb.clamp(p.kneeDb);
        recalc();
    }
    const CompParams& params() const { return p_; }
    void reset() { env_.reset(); grDb_ = 0.f; }

    void process(float* buf, int n, int channels) {
        if (!p_.enabled || !buf || n <= 0 || !detail::validChannels(channels)) return;
        for (int i = 0; i < n; ++i) {
            float* f = buf + static_cast<size_t>(i) * channels;
            const float lvl = detail::toDb(env_.tick(detail::framePeak(f, channels), detRel_));
            const float target = gainReductionDb(lvl);
            const float c = (target > grDb_) ? atk_ : rel_;
            grDb_ = detail::flushDenorm(target + c * (grDb_ - target));
            const float g = detail::fromDb(p_.makeupDb - grDb_);
            for (int c2 = 0; c2 < channels; ++c2) f[c2] *= g;
        }
    }
    float gainReductionNowDb() const { return grDb_; }
private:
    float gainReductionDb(float lvl) const {
        const float slope = 1.f - 1.f / p_.ratio;
        const float over = lvl - p_.thresholdDb;
        const float k = p_.kneeDb;
        if (2.f * over < -k) return 0.f;
        if (k > 0.f && 2.f * std::fabs(over) <= k) {
            const float x = over + k * 0.5f;
            return slope * x * x / (2.f * k);
        }
        return slope * over;
    }
    void recalc() {
        atk_ = detail::timeCoef(p_.attackMs, sr_);
        rel_ = detail::timeCoef(p_.releaseMs, sr_);
        detRel_ = detail::timeCoef(10.f, sr_);
    }
    CompParams p_{};
    double sr_ = 48000.0;
    detail::PeakEnv env_;
    float grDb_ = 0.f, atk_ = 0.f, rel_ = 0.f, detRel_ = 0.f;
};

// ------------------------------------------------------------------ Limiter
// Brickwall look-ahead peak limiter (EZ-added; reference has none).
// Gain = moving average (length L) of the sliding minimum (length L+1) of the required gain,
// so every peak is reached by a ramp and never exceeds the ceiling. A final hard clamp
// is a safety net only. Latency = lookahead samples (0 when lookahead is 0). Min window L+1, average window L,
// so every averaged gain term covers the sample being output.
struct LimiterParams {
    bool  enabled = false;
    float ceilingDb = kLimiterDefaultCeilingDb;
    float lookaheadMs = 2.f;
    float releaseMs = 50.f;
};

class Limiter {
public:
    static constexpr int kMaxLook = 1024;   // samples; covers 5 ms up to 192 kHz
    void prepare(double sampleRate) { sr_ = sampleRate > 0 ? sampleRate : 48000.0; recalc(); reset(); }
    void setParams(const LimiterParams& p) {
        const int wasLook = look_;
        p_.enabled = p.enabled;
        p_.ceilingDb = kLimiterCeilingDb.clamp(p.ceilingDb);
        p_.lookaheadMs = kLimiterLookaheadMs.clamp(p.lookaheadMs);
        p_.releaseMs = kLimiterReleaseMs.clamp(p.releaseMs);
        recalc();
        if (look_ != wasLook) reset();
    }
    const LimiterParams& params() const { return p_; }
    int latencySamples() const { return look_; }
    void reset() {
        for (auto& ch : delay_) ch.fill(0.f);
        minVal_.fill(1.f); minIdx_.fill(0); avgRing_.fill(1.f);
        qHead_ = qTail_ = 0; pos_ = 0; slot_ = 0; avgSum_ = look_; relG_ = 1.f;
    }

    void process(float* buf, int n, int channels) {
        if (!p_.enabled || !buf || n <= 0 || !detail::validChannels(channels)) return;
        for (int i = 0; i < n; ++i) {
            float* f = buf + static_cast<size_t>(i) * channels;
            const float peak = detail::framePeak(f, channels);
            const float need = (peak > ceil_) ? ceil_ / peak : 1.f;
            const int L = look_;
            if (L <= 0) {   // zero lookahead: instant gain, still brickwall
                for (int c = 0; c < channels; ++c) f[c] = std::clamp(f[c] * need, -ceil_, ceil_);
                continue;
            }
            // sliding minimum over the last L+1 required gains (monotonic deque)
            while (qHead_ != qTail_ && minVal_[(qTail_ - 1 + kQ) % kQ] >= need) qTail_ = (qTail_ - 1 + kQ) % kQ;
            minVal_[qTail_] = need; minIdx_[qTail_] = pos_; qTail_ = (qTail_ + 1) % kQ;
            while (minIdx_[qHead_] <= pos_ - L - 1) qHead_ = (qHead_ + 1) % kQ;
            float m = minVal_[qHead_];
            // release smoothing: gain may fall at once, recovers slowly
            relG_ = std::min(m, 1.f - relCoef_ * (1.f - relG_));
            m = relG_;
            // moving average of m over L samples
            const int slot = slot_;
            slot_ = (slot_ + 1 >= L) ? 0 : slot_ + 1;
            avgSum_ += static_cast<double>(m) - static_cast<double>(avgRing_[slot]);
            avgRing_[slot] = m;
            const float g = static_cast<float>(avgSum_ / L);
            // delay line, apply gain
            for (int c = 0; c < channels; ++c) {
                auto& d = delay_[c];
                const float out = d[slot];
                d[slot] = f[c];
                f[c] = std::clamp(out * g, -ceil_, ceil_);
            }
            ++pos_;
            if (pos_ >= (1 << 29)) rebase();
        }
    }
private:
    static constexpr int kQ = kMaxLook + 2;
    void recalc() {
        ceil_ = detail::fromDb(p_.ceilingDb);
        look_ = std::min(kMaxLook, static_cast<int>(p_.lookaheadMs * 0.001 * sr_ + 0.5));
        relCoef_ = detail::timeCoef(p_.releaseMs, sr_);
    }
    void rebase() {   // keep indices small; audio state untouched
        const int base = pos_ - L_window();
        for (auto& ix : minIdx_) ix -= base;
        pos_ -= base;
    }
    int L_window() const { return look_; }
    LimiterParams p_{};
    double sr_ = 48000.0;
    float ceil_ = 0.891f, relCoef_ = 0.f, relG_ = 1.f;
    int look_ = 0;
    std::array<std::array<float, kMaxLook>, kMaxChannels> delay_{};
    std::array<float, kQ> minVal_{};
    std::array<int, kQ> minIdx_{};
    std::array<float, kMaxLook> avgRing_{};
    int qHead_ = 0, qTail_ = 0, pos_ = 0, slot_ = 0;
    double avgSum_ = 0.0;
};

}  // namespace ez::micchain
