// Biquad.h - RBJ cookbook biquad, transposed direct form II, per-channel state (EZS-025 P3).
// Header-only, no JUCE, no heap. Generic: reused by MicEq.h and (later) per-channel EQ (P6).
// Interleaved float I/O, 1..8 channels. Coefficients and state are double.
#pragma once
#include <cmath>
#include "MicChainSpec.h"
namespace ez::micchain {

enum class BiquadType { Peak, LowShelf, HighShelf, HighPass, LowPass, Notch, BandPass };

class Biquad {
public:
    // gainDb is used by Peak/LowShelf/HighShelf only. BandPass is constant 0 dB peak gain.
    // freq is clamped to 20 Hz .. 0.45*fs, q to 0.1..10, gain to +-24 dB: always stable.
    void set(BiquadType t, double fs, double freqHz, double q, double gainDb = 0.0) {
        const double f = clampd(freqHz, 20.0, 0.45 * fs);
        const double Q = clampd(q, 0.1, 10.0);
        const double g = clampd(gainDb, -24.0, 24.0);
        const double A = std::pow(10.0, g / 40.0);
        const double w0 = 2.0 * kPi * f / fs, cw = std::cos(w0), sw = std::sin(w0);
        const double al = sw / (2.0 * Q);
        double b0, b1, b2, a0, a1, a2;
        switch (t) {
        case BiquadType::Peak:
            b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A; break;
        case BiquadType::LowShelf: {
            const double s = 2.0 * std::sqrt(A) * al;
            b0 = A * ((A + 1) - (A - 1) * cw + s); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - s);
            a0 = (A + 1) + (A - 1) * cw + s; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - s; break; }
        case BiquadType::HighShelf: {
            const double s = 2.0 * std::sqrt(A) * al;
            b0 = A * ((A + 1) + (A - 1) * cw + s); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - s);
            a0 = (A + 1) - (A - 1) * cw + s; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - s; break; }
        case BiquadType::HighPass:
            b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
        case BiquadType::LowPass:
            b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
        case BiquadType::Notch:
            b0 = 1; b1 = -2 * cw; b2 = 1; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
        default: // BandPass, constant 0 dB peak
            b0 = al; b1 = 0; b2 = -al; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; break;
        }
        c0_ = b0 / a0; c1_ = b1 / a0; c2_ = b2 / a0; d1_ = a1 / a0; d2_ = a2 / a0;
    }
    void reset() { for (auto& r : z_) r[0] = r[1] = 0.0; }

    // One sample on one channel (0..7).
    float tick(int ch, float x) {
        double* z = z_[ch];
        const double in = x, y = c0_ * in + z[0];
        z[0] = c1_ * in - d1_ * y + z[1];
        z[1] = c2_ * in - d2_ * y;
        if (std::fabs(z[0]) < 1e-30) z[0] = 0.0;   // flush: no denormal tails on silence
        if (std::fabs(z[1]) < 1e-30) z[1] = 0.0;
        return static_cast<float>(y);
    }
    void process(float* interleaved, int frames, int channels) {
        if (channels < 1 || channels > kMaxChannels) return;
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < channels; ++c) { float& s = interleaved[i * channels + c]; s = tick(c, s); }
    }
private:
    static constexpr double kPi = 3.14159265358979323846;
    static double clampd(double v, double lo, double hi) { return !(v >= lo) ? lo : (v > hi ? hi : v); }
    double c0_ = 1, c1_ = 0, c2_ = 0, d1_ = 0, d2_ = 0;
    double z_[kMaxChannels][2] = {};
};

}  // namespace ez::micchain
