// MicChainSpec.h - reference mic-chain constants (EZS-025 P1/P2). Header-only, no JUCE.
// Ranges come from beacn-lib (see THIRD-PARTY-NOTICES.txt). Defaults are EZ choices.
// Code-vs-comment conflicts in the referenced library: the WIDER range is used (P2 choice):
//   compressor threshold: code -40, comment -50  -> -50 .. 0
//   compressor attack:    code 1,   comment 0    -> 0 .. 2000 (0 = instant)
#pragma once
namespace ez::micchain {

struct Range {
    float lo, hi;
    // NaN-safe: a NaN or -inf input returns lo, +inf returns hi.
    constexpr float clamp(float v) const { return !(v >= lo) ? lo : (v > hi ? hi : v); }
};

// Stage order (inferred): gain -> EQ -> gate -> suppressor -> compressor -> de-esser -> exciter -> limiter
enum class Stage { Gain, EQ, Gate, Suppressor, Compressor, DeEsser, Exciter, Limiter };

// Gate / expander (reference keys expander.rs)
constexpr Range kGateThresholdDb{-90.f, 0.f};
constexpr Range kGateRatio{1.f, 10.f};
constexpr Range kGateAttackMs{1.f, 2000.f};
constexpr Range kGateReleaseMs{1.f, 2000.f};
// Gate BETTER items (EZ-added, not reference)
constexpr Range kGateHysteresisDb{0.f, 12.f};
constexpr Range kGateHoldMs{0.f, 500.f};
constexpr Range kGateFloorDb{-90.f, 0.f};      // max attenuation

// Compressor (reference keys compressor.rs, widened ranges, see top)
constexpr Range kCompThresholdDb{-50.f, 0.f};
constexpr Range kCompRatio{1.f, 16.f};
constexpr Range kCompAttackMs{0.f, 2000.f};
constexpr Range kCompReleaseMs{1.f, 2000.f};
constexpr Range kCompMakeupDb{0.f, 12.f};
constexpr Range kCompKneeDb{0.f, 12.f};        // EZ-added soft knee (reference has none)

// Limiter (EZ-added, reference has none)
constexpr Range kLimiterCeilingDb{-12.f, 0.f};
constexpr Range kLimiterLookaheadMs{0.f, 5.f};
constexpr Range kLimiterReleaseMs{1.f, 1000.f};
constexpr float kLimiterDefaultCeilingDb = -1.0f;

// EQ (reference eq_common.rs, 9 bands; P3)
constexpr int kEqBands = 9;
constexpr Range kEqGainDb{-12.f, 12.f};
constexpr Range kEqFreqHz{20.f, 20000.f};
constexpr Range kEqQ{0.1f, 10.f};
enum class EqBandType { NotSet, LowPass, HighPass, Notch, Bell, LowShelf, HighShelf };

// De-esser (reference deesser.rs: Amount 0..100 only; P3 adds frequency, threshold = EZ-added)
constexpr Range kDeEssAmountPct{0.f, 100.f};
constexpr Range kDeEssFreqHz{2000.f, 12000.f};     // EZ-added sibilance centre
constexpr Range kDeEssThresholdDb{-60.f, 0.f};     // EZ-added detector threshold
constexpr float kDeEssMaxReductionDb = 12.f;       // Amount 100% = this much reduction (EZ choice)

// Suppressor (reference suppressor.rs; P4). Amount 0..100 %, Style, Sensitivity dB, AdaptTime ms.
enum class SuppressorStyle { Instant, Adaptive, Snapshot };
constexpr Range kSuppAmountPct{0.f, 100.f};
constexpr Range kSuppSensitivityDb{-120.f, -60.f};   // EZ meaning: lowest level the noise estimate may reach
constexpr Range kSuppAdaptMs{100.f, 5000.f};
constexpr float kSuppDefaultAdaptMs = 1000.f;        // EZ choice
constexpr float kSuppDefaultSensitivityDb = -100.f;  // EZ choice
constexpr float kSuppMaxReductionDb = 30.f;          // Amount 100% = noise floor pulled down at most this far (EZ choice)

constexpr int kMaxChannels = 8;

}  // namespace ez::micchain
