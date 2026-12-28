#pragma once
// ProfileCrossfade.h - fades the 8x6 send levels from the old profile to the new one.
// Pure code: no JUCE, no device, no clock. The caller owns the timer and passes elapsed ms to tick().
// Levels are the console's integer send percents (levels[channel][bus]), stored flat: index = channel*6 + bus.
#include <algorithm>
#include <array>

namespace ez::mix {

class ProfileCrossfade {
public:
    static constexpr int kChannels = 8, kBuses = 6, kCount = kChannels * kBuses;
    static constexpr int kDefaultDurationMs = 250;
    static constexpr int kStepMs = 20;               // suggested timer period for the caller
    using Levels = std::array<int, kCount>;

    // Begin a fade. durationMs <= 0 means a jump: done() is true at once and current() is `to`.
    void start(const Levels& from, const Levels& to, int durationMs = kDefaultDurationMs) {
        from_ = from; to_ = to; now_ = from;
        duration_ = (std::max)(0, durationMs); elapsed_ = 0;
        if (duration_ == 0) now_ = to_;
    }
    // A new target while a fade runs begins from the levels shown now (no snap back).
    void retarget(const Levels& to, int durationMs = kDefaultDurationMs) { start(now_, to, durationMs); }

    // Move time forward by dtMs and return the levels for now.
    const Levels& tick(int dtMs) {
        if (done()) return now_;
        elapsed_ = (int)(std::min<long long>)(duration_, (long long)elapsed_ + (std::max)(0, dtMs));
        for (int i = 0; i < kCount; ++i) now_[(size_t)i] = lerp(from_[(size_t)i], to_[(size_t)i]);
        return now_;
    }
    const Levels& current() const { return now_; }
    bool done() const { return elapsed_ >= duration_; }

private:
    int lerp(int a, int b) const {
        if (elapsed_ >= duration_) return b;
        const long long d = (long long)(b - a) * elapsed_;
        const long long q = (d >= 0 ? d + duration_ / 2 : d - duration_ / 2) / duration_;   // round to nearest
        return a + (int)q;
    }
    Levels from_{}, to_{}, now_{};
    int duration_ = 0, elapsed_ = 0;
};

} // namespace ez::mix
