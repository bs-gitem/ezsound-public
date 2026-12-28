#pragma once
#include <JuceHeader.h>
#include <cmath>

namespace ez::playbackProfile {
inline constexpr const char* effects[]{"clarity","ambience","surround","dynamicboost","bass"};
inline bool numberIn(const juce::var& value,float low,float high) {
    if (!value.isInt() && !value.isInt64() && !value.isDouble()) return false;
    const double n=value;
    return std::isfinite(n) && n>=low && n<=high;
}

inline bool valid(const juce::var& data) {
    if (!data.isObject()) return false;
    const auto eq=data["equalizer"],fx=data["effects"];
    if (!eq.isObject() || !fx.isObject() || !eq["num_bands"].isInt()) return false;
    const int count=int(eq["num_bands"]);
    if (count!=5 && count!=10 && count!=15 && count!=20 && count!=31) return false;
    if (!numberIn(eq["master_gain"],-20,20) || !numberIn(eq["balance"],-20,20) ||
        !numberIn(eq["filter_q"],1,3) || !numberIn(eq["volume_leveling"],0,4)) return false;
    const auto bands=eq["bands"];
    if (!bands.isArray() || bands.size()!=count) return false;
    for (const auto& band:*bands.getArray())
        if (!band.isObject() || !numberIn(band["frequency"],1,24000) ||
            !numberIn(band["gain"],-12,12)) return false;
    for (const auto* effect:effects)
        if (!numberIn(fx[effect],0,10)) return false;
    return true;
}

// Copy playback-shaping values only. Power, output devices and local paths do
// not belong to a portable sound profile.
inline juce::var fromStudio(const juce::var& studioState) {
    juce::var snapshot(new juce::DynamicObject);
    snapshot.getDynamicObject()->setProperty("equalizer",studioState["equalizer"]);
    snapshot.getDynamicObject()->setProperty("effects",studioState["effects"]);
    return valid(snapshot)?snapshot:juce::var();
}
}
