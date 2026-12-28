// MicEq.h - 9-band parametric EQ and split-band de-esser (EZS-025 P3). Header-only, no JUCE, no heap.
// Interleaved float, 1..8 channels. Channels outside 1..8: no-op. Zero latency.
#pragma once
#include <cmath>
#include "Biquad.h"
namespace ez::micchain {

struct EqBand {
    EqBandType type = EqBandType::NotSet;
    bool enabled = false;
    float freqHz = 1000.f, gainDb = 0.f, q = 0.707f;
};

class ParametricEq {
public:
    EqBand bands[kEqBands];
    bool enabled = false;
    void prepare(double sampleRate) { fs_ = sampleRate; update(); }
    // Call after editing bands/enabled (not from the audio thread while process runs).
    void update() {
        for (int i = 0; i < kEqBands; ++i) {
            EqBand& b = bands[i];
            const bool wasActive = active_[i];
            b.freqHz = kEqFreqHz.clamp(b.freqHz); b.gainDb = kEqGainDb.clamp(b.gainDb); b.q = kEqQ.clamp(b.q);
            active_[i] = b.enabled && b.type != EqBandType::NotSet;
            // gain-based types with 0 dB are an exact identity: skip so a flat EQ is bit-exact
            if ((b.type == EqBandType::Bell || b.type == EqBandType::LowShelf || b.type == EqBandType::HighShelf) && b.gainDb == 0.f)
                active_[i] = false;
            if (!active_[i]) continue;
            if (!wasActive) f_[i].reset();
            BiquadType t = BiquadType::Peak;
            switch (b.type) {
            case EqBandType::LowPass: t = BiquadType::LowPass; break;
            case EqBandType::HighPass: t = BiquadType::HighPass; break;
            case EqBandType::Notch: t = BiquadType::Notch; break;
            case EqBandType::LowShelf: t = BiquadType::LowShelf; break;
            case EqBandType::HighShelf: t = BiquadType::HighShelf; break;
            default: break;
            }
            f_[i].set(t, fs_, b.freqHz, b.q, b.gainDb);
        }
    }
    void reset() { for (auto& f : f_) f.reset(); }
    void process(float* x, int frames, int channels) {
        if (!enabled || channels < 1 || channels > kMaxChannels) return;
        for (int i = 0; i < kEqBands; ++i) if (active_[i]) f_[i].process(x, frames, channels);
    }
private:
    double fs_ = 48000.0;
    Biquad f_[kEqBands];
    bool active_[kEqBands] = {};
};

struct DeEssParams {
    bool enabled = false;
    float amountPct = 50.f;     // 0..100: max reduction = amount/100 * kDeEssMaxReductionDb
    float freqHz = 6500.f;      // sibilance centre
    float thresholdDb = -35.f;  // band level above which reduction starts
};

// Split-band: out = x - (1-g) * bandpass(x). Only the sibilance band is reduced.
// Reduction = clamp(bandLevelDb - threshold, 0, maxReduction), smoothed. Detector linked across channels.
class DeEsser {
public:
    void prepare(double sr) {
        fs_ = sr; atk_ = std::exp(-1.0 / (0.0005 * sr)); rel_ = std::exp(-1.0 / (0.030 * sr));
        gAtk_ = std::exp(-1.0 / (0.001 * sr)); gRel_ = std::exp(-1.0 / (0.040 * sr));
        reset(); setParams(p_);
    }
    void setParams(DeEssParams p) {
        p.amountPct = kDeEssAmountPct.clamp(p.amountPct); p.freqHz = kDeEssFreqHz.clamp(p.freqHz);
        p.thresholdDb = kDeEssThresholdDb.clamp(p.thresholdDb);
        p_ = p; maxRedDb_ = p.amountPct / 100.0 * kDeEssMaxReductionDb;
        for (auto& b : bp_) b.set(BiquadType::BandPass, fs_, p.freqHz, 1.5);
    }
    void reset() { env_ = 0; gr_ = 0; for (auto& b : bp_) b.reset(); }
    double lastReductionDb() const { return gr_; }
    void process(float* x, int frames, int channels) {
        if (!p_.enabled || p_.amountPct <= 0.f || channels < 1 || channels > kMaxChannels) return;
        for (int i = 0; i < frames; ++i) {
            float band[kMaxChannels]; double pk = 0;
            for (int c = 0; c < channels; ++c) { band[c] = bp_[0].tick(c, x[i * channels + c]); pk = std::fmax(pk, std::fabs((double)band[c])); }
            env_ = pk > env_ ? atk_ * env_ + (1 - atk_) * pk : rel_ * env_ + (1 - rel_) * pk;
            const double lvl = 20.0 * std::log10(env_ + 1e-12);
            double target = lvl - p_.thresholdDb; target = target < 0 ? 0 : (target > maxRedDb_ ? maxRedDb_ : target);
            gr_ = target > gr_ ? gAtk_ * gr_ + (1 - gAtk_) * target : gRel_ * gr_ + (1 - gRel_) * target;
            if (gr_ < 1e-9) gr_ = 0;
            const double k = 1.0 - std::pow(10.0, -gr_ / 20.0);   // portion of the band removed
            for (int c = 0; c < channels; ++c) x[i * channels + c] = static_cast<float>(x[i * channels + c] - k * band[c]);
        }
    }
private:
    double fs_ = 48000.0, atk_ = 0, rel_ = 0, gAtk_ = 0, gRel_ = 0, env_ = 0, gr_ = 0, maxRedDb_ = 0;
    DeEssParams p_;
    Biquad bp_[1];
};

}  // namespace ez::micchain
