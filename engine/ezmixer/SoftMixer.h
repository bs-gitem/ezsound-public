// SPDX-License-Identifier: AGPL-3.0-or-later
// EZ Sound software mixer: up to 8 stereo inputs, 2 stereo buses. Standard C++17 only. See README.md.
#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace ez::softmix {

inline constexpr int sampleRate = 48000;   // every input and both buses
inline constexpr int maxInputs = 8;
inline constexpr int busCount = 2;
inline constexpr int maxFrames = 4096;     // largest process() block and largest InputConfig::packetFrames
inline constexpr float maxGain = 4.f;      // about +12 dB
inline constexpr int gainRampFrames = 480; // 10 ms, for every gain, mute and master change
inline constexpr int edgeFadeFrames = 240; // 5 ms, where an input starts, starves or jumps

enum class Bus : int { personal, audience };

struct InputConfig {
    // true: the input has its own clock. It gets a buffer and drift correction.
    // false: the input uses the output clock. No added delay, no resampler. Push the frames before process() needs them.
    bool ownClock = true;
    int packetFrames = 480;                // largest push() that is normal for this input
};

struct Config {
    std::array<InputConfig, maxInputs> inputs{};
    int outputFrames = 0;                  // largest normal process() block; 0 = learn it from the calls
};

struct InputStats {
    std::uint64_t starvations = 0;         // times a playing input ran dry
    std::uint64_t resyncs = 0;             // times old audio was skipped to bound the delay
    std::uint64_t droppedFrames = 0;       // frames push() refused because the buffer was full
    std::uint64_t badSamples = 0;          // NaN, infinity or beyond +/-1e6, replaced by 0
    int queuedFrames = 0;                  // at the start of the last process() call
    float ratePpm = 0.f;                   // present drift correction
    bool playing = false;
};

class SoftMixer {
public:
    explicit SoftMixer(const Config& config = {});   // allocates; throws std::invalid_argument on a bad config
    ~SoftMixer();
    SoftMixer(const SoftMixer&) = delete;
    SoftMixer& operator=(const SoftMixer&) = delete;

    // Control side. Any thread, lock-free. false = refused, nothing changed.
    // Every send starts at gain 0, so nothing reaches a bus before the caller asks for it.
    bool setGain(int input, Bus bus, float linear) noexcept;    // 0 to maxGain
    bool setMute(int input, Bus bus, bool muted) noexcept;      // keeps the gain
    bool setMaster(Bus bus, float linear) noexcept;             // 0 to maxGain, starts at 1

    // The caller must quiesce both capture and output for this input.
    bool resetInput(int input) noexcept;

    // Capture side. One thread at a time for each input. Interleaved stereo.
    // false = the whole packet was dropped (buffer full or bad arguments).
    bool push(int input, const float* stereo, int frames) noexcept;

    // Output side. One thread. Overwrites both interleaved stereo buffers.
    // false = bad arguments; the buffers are silence when frames > maxFrames.
    bool process(float* personal, float* audience, int frames) noexcept;

    // Any thread, lock-free.
    InputStats stats(int input) const noexcept;
    std::uint64_t overFullScaleSamples(Bus bus) const noexcept;

    // Frames that an own-clock input keeps queued beyond the present output block.
    static int reserveFrames(const InputConfig& input) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace ez::softmix
