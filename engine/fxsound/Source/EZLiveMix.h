#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include "ListeningMute.h"

namespace bj {
// The DSP engine's input. The engine plays what arrives here to its own output.
constexpr char dspEndpointName[] = "FxSound Speakers (FxSound Audio Enhancer)";

constexpr int liveMixSampleRate = 48000;
using SourceBlock = std::function<void(int source, float* stereo, int frames)>;
// Only the selected Personal output can use the pre-DSP tap. Gain is supplied
// by the caller's headphone and mute policy, with zero meaning no sidetone.
struct PersonalMicTap {
    int source=-1;
    std::function<float(bool alternate)> gain;
};
bool checkPersonalMicTap();
// Offline: Personal A/B bus 0 is silenced after the mix when muted, every other bus is untouched.
bool checkPersonalOutputMute();
bool checkPersonalRelayBuffer();

struct LiveMeterObserver {
    void* context = nullptr;
    void (*submitted)(void*, const juce::String& endpointId, int outputIndex,
        uint32_t frameCount, const std::array<float, 2>& peak,
        const std::array<double, 2>& sumSquares) noexcept = nullptr;
};

// Runs synchronously on the caller's worker thread. The app passes a cancellation flag;
// explicit endpoint IDs keep a device disconnect from changing the destination.
juce::var runLiveMix(const juce::var& profile, const std::atomic<bool>& stop,
                     unsigned durationMs, std::function<void()> started={},std::function<float(int,int)> gain={},
                     std::function<bool()> listenB={}, bool validateOnly=false, SourceBlock sourceBlock={}, PersonalMicTap micTap={},
                     const ezsound::listening::PersonalOutputMute* personalMute=nullptr, LiveMeterObserver observer={});
}
