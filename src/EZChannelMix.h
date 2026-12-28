// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ez::mix {
enum class Bus : std::size_t { personal, audience, recording, voiceChat };

class FaderRatio {
public:
    void remember(double personal, double audience) noexcept {
        anchor = {personal, audience};
        if (personal == 0 && audience == 0) anchor = {1.0, 1.0};
    }
    std::array<double,2> move(int bus, double target, double currentOther, double maximum) noexcept {
        const int other = 1 - bus;
        std::array<double,2> next{};
        if (anchor[bus] == 0.0) {
            next[bus] = target;
            next[other] = currentOther;
            if (target > 0) remember(next[0], next[1]);
        } else {
            const auto scale = (std::min)(target / anchor[bus], maximum / (std::max)(anchor[0], anchor[1]));
            next = {anchor[0] * scale, anchor[1] * scale};
        }
        return next;
    }
private:
    std::array<double,2> anchor{{1.0,1.0}};
};

// Master and audience mute are independent latches. An audience mute never
// blocks chat or a separate recording send. Toggle operations preserve faders.
class ChannelMix {
public:
    double gain(Bus bus) const noexcept { return gains[static_cast<std::size_t>(bus)]; }
    double effectiveGain(Bus bus) const noexcept {
        if (everywhere || (stream && bus == Bus::audience)) return 0.0;
        return gain(bus);
    }
    void setGain(Bus bus, double value) noexcept {
        if (!std::isfinite(value)) return;
        value = std::clamp(value, 0.0, 1.0);
        gains[static_cast<std::size_t>(bus)] = value;
        if (pairLinked && (bus == Bus::personal || bus == Bus::audience)) {
            const auto moved = static_cast<int>(bus);
            const auto pair = ratio.move(moved, value, gains[1-moved], 1.0);
            gains[0] = pair[0];
            gains[1] = pair[1];
        }
    }
    void toggleEverywhere() noexcept { everywhere = !everywhere; }
    void toggleStream() noexcept { stream = !stream; }
    bool mutedEverywhere() const noexcept { return everywhere; }
    bool mutedStream() const noexcept { return stream; }
    bool linked() const noexcept { return pairLinked; }
    void setLinked(bool value) noexcept {
        if (value && !pairLinked) ratio.remember(gains[0], gains[1]);
        pairLinked = value;
    }

private:
    FaderRatio ratio;
    std::array<double, 4> gains{{1., 1., 1., 1.}};
    bool everywhere = false, stream = false, pairLinked = false;
};
} // namespace ez::mix
