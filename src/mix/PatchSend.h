#pragma once

#include <cstddef>

namespace ez::mix {

// Derive a send level without changing the channel's configured gain or mute state.
constexpr int effectiveSendPercent(int gainPercent, bool muted, bool routed) noexcept {
    return routed && !muted ? gainPercent : 0;
}

// Add an interleaved PCM send to the destination. Count is in samples across all channels.
inline void mixPatchSend(int gainPercent, bool muted, bool routed,
                         const float* input, float* destination, std::size_t sampleCount) noexcept {
    const auto effectivePercent = effectiveSendPercent(gainPercent, muted, routed);
    if (effectivePercent == 0) return;

    const float scale = effectivePercent * .01f;
    for (std::size_t sample = 0; sample < sampleCount; ++sample)
        destination[sample] += input[sample] * scale;
}

}
