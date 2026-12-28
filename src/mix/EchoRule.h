// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace ez::echo {
enum class Tag { unknown, speaker, ears };

struct Decision {
    bool warn;
    bool allowSidetone;
};

constexpr Decision evaluate(bool micOnAudience, Tag output, bool hardwareMonitor = false)
{
    const bool speaker = output == Tag::speaker;
    return {micOnAudience && speaker, !speaker && !micOnAudience && !hardwareMonitor};
}
} // namespace ez::echo
