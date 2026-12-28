#pragma once
#include <array>
#include <cstddef>
#include <iostream>
#include "../MuteModel.h"
#include "PatchSend.h"

namespace ez::patchchecks {
using Block = std::array<float, 6>;
using Buses = std::array<Block, 6>;

constexpr int mic = 5;
constexpr int music = 2;
constexpr auto audience = ez::MuteModel::audience;
constexpr Block micSamples{.5f, -.25f, -.5f, .75f, .25f, -.5f};
constexpr Block musicSamples{-.25f, .5f, .25f, -.5f, .5f, .25f};

inline Buses render(int channel, const Block& input, const std::array<int, 6>& levels,
             const ez::MuteModel::Matrix& mutes) {
    Buses outputs{};
    for (std::size_t bus = 0; bus < outputs.size(); ++bus) {
        ez::mix::mixPatchSend(levels[bus], mutes[channel][bus], true,
                              input.data(), outputs[bus].data(), input.size());
    }
    return outputs;
}

inline int fail(const char* reason) {
    std::cerr << reason << '\n';
    return 1;
}
inline int run() {
    ez::MuteModel::Matrix mutes{};
    ez::MuteModel model(mutes);
    constexpr std::array<int, 6> micLevels{75, 50, 25, 100, 75, 50};
    constexpr std::array<int, 6> musicLevels{50, 100, 25, 75, 50, 25};
    const auto originalMutes = mutes;
    const auto baselineMic = render(mic, micSamples, micLevels, mutes);
    const auto baselineMusic = render(music, musicSamples, musicLevels, mutes);
    constexpr Block expectedMicAudience{.25f, -.125f, -.25f, .375f, .125f, -.25f};
    if (baselineMic[audience] != expectedMicAudience || baselineMusic[audience] != musicSamples)
        return fail("Baseline stereo Audience sends do not match configured gains");

    if (model.flatPress(mic) != (1 << audience))
        return fail("Mic Audience button changed an unexpected bus");

    auto expectedMutes = originalMutes;
    expectedMutes[mic][audience] = true;
    if (mutes != expectedMutes)
        return fail("Mic Audience mute affected another stored mute");

    auto expectedMic = baselineMic;
    expectedMic[audience] = {};
    if (render(mic, micSamples, micLevels, mutes) != expectedMic)
        return fail("Mic Audience was not silent or another mic bus changed");
    if (render(music, musicSamples, musicLevels, mutes) != baselineMusic)
        return fail("Music sends changed after Mic Audience mute");

    auto combinedAudience = baselineMusic[audience];
    ez::mix::mixPatchSend(micLevels[audience], mutes[mic][audience], true,
                          micSamples.data(), combinedAudience.data(), micSamples.size());
    if (combinedAudience != baselineMusic[audience])
        return fail("Muted Mic Audience send affected the mixed bus");

    if (ez::mix::effectiveSendPercent(micLevels[audience], mutes[mic][audience], true) != 0 ||
        ez::mix::effectiveSendPercent(micLevels[audience], false, false) != 0)
        return fail("Effective matrix level was nonzero for a muted or unrouted send");

    auto unroutedAudience = baselineMusic[audience];
    ez::mix::mixPatchSend(micLevels[audience], false, false,
                          micSamples.data(), unroutedAudience.data(), micSamples.size());
    if (unroutedAudience != baselineMusic[audience])
        return fail("Unrouted Mic Audience contributed to the mixed bus");

    if (model.flatPress(mic) != (1 << audience) || mutes != originalMutes ||
        ez::mix::effectiveSendPercent(micLevels[audience], mutes[mic][audience], true) != micLevels[audience] ||
        render(mic, micSamples, micLevels, mutes) != baselineMic ||
        render(music, musicSamples, musicLevels, mutes) != baselineMusic)
        return fail("Unmute did not restore the original sends exactly");

    std::cout << "PASS: Mic Audience stereo mute, unrouted silence and exact restoration; other sends unchanged.\n";
    return 0;
}

} // namespace ez::patchchecks
