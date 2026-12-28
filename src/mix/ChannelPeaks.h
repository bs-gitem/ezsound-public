// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-082 M1: the one reader of real left and right peaks, for the session mixer and the endpoint meters.
#pragma once
#include "SessionChannelVolume.h"
#include <endpointvolume.h>

namespace ezmix {
// Zero channels means an idle session has no open stream, so its peak is zero on both sides.
// A mono source gives the same value on both sides. More than two channels: the front pair.
// Only an unreadable count or peak gives nothing.
inline std::optional<StereoPeak> readStereoPeak(IAudioMeterInformation& meter) {
    UINT count{};
    std::array<float, 32> values{};
    if (FAILED(meter.GetMeteringChannelCount(&count))) return {};
    if (count == 0) return StereoPeak{0, 0};
    if (count > values.size()
        || FAILED(meter.GetChannelsPeakValues(count, values.data()))) return {};
    return StereoPeak{values[0], values[count > 1 ? 1 : 0]};
}
} // namespace ezmix
