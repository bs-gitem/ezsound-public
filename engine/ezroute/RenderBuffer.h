// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "../ezmixer/SoftMixer.h"
#include <algorithm>

namespace ez::ownaudio {

inline constexpr int captureChunkFrames = 240;
inline constexpr int renderQueueFrames = 240;
inline constexpr int maxRenderQueueFrames = 960;
inline constexpr int renderPollFrames = softmix::sampleRate / 1000;

constexpr int renderTargetFrames(int devicePeriodFrames)
{
    return std::clamp(devicePeriodFrames + renderPollFrames, renderQueueFrames, maxRenderQueueFrames);
}

inline softmix::Config routeMixerConfig()
{
    softmix::Config config;
    config.outputFrames = renderQueueFrames;
    for (auto& input : config.inputs) input.packetFrames = captureChunkFrames;
    return config;
}

} // namespace ez::ownaudio
