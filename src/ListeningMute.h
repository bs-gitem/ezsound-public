// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>

namespace ezsound::listening {

// Owned by the listening engine. Apply at final Personal A/B render, after
// the channel mix and sidetone. The audio worker reads once per output block.
//
// A change of state fades over ONE block (linear), so the mute does not click. Each Personal output
// keeps its own fade level (`lane`: 0 = Personal A, 1 = Personal B), because both render on bus 0.
// `lane` has no default: every caller says which Personal output it renders. Call `silenceIfMuted` for one lane from one thread only (the audio worker).
class PersonalOutputMute final {
public:
    static constexpr int lanes = 2;

    void setListeningMuted(bool on) noexcept { muted.store(on, std::memory_order_relaxed); }
    bool isListeningMuted() const noexcept { return muted.load(std::memory_order_relaxed); }

    // True when the block was changed: faded, or silenced.
    bool silenceIfMuted(int bus, float* stereo, std::size_t frames, int lane) const noexcept
    {
        if (bus != 0 || frames == 0)
            return false;
        const float target = muted.load(std::memory_order_relaxed) ? 0.f : 1.f;
        float& level = levels[lane == 1 ? 1 : 0];
        if (level == target) {
            if (target == 1.f)
                return false;
            std::fill_n(stereo, frames * 2, 0.f);
            return true;
        }
        const float start = level;
        for (std::size_t i = 0; i < frames; ++i) {
            const float gain = start + (target - start) * static_cast<float>(i + 1) / static_cast<float>(frames);
            stereo[i * 2] *= gain;
            stereo[i * 2 + 1] *= gain;
        }
        level = target;
        return true;
    }

private:
    std::atomic<bool> muted{false};
    mutable float levels[lanes]{1.f, 1.f};   // 1 = audible, 0 = silent. Audio thread only.
};

template<class Engine, class Refresh>
void setListeningMute(bool& modelMuted, Engine& engine, bool on, const Refresh& refresh)
{
    engine.setListeningMuted(on);
    modelMuted = on;
    refresh();
}

template<class Engine, class Refresh>
void pressListeningMute(bool& modelMuted, Engine& engine, const Refresh& refresh)
{
    setListeningMute(modelMuted, engine, !modelMuted, refresh);
}

} // namespace ezsound::listening
