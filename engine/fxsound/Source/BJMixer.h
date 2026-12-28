#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <optional>

namespace bj {
juce::var discoverMixer();
juce::var renderFixture(const juce::String& json);
juce::var setSession(const juce::String& endpoint,const juce::String& session,bool mute,juce::var value);
int mixerCommand(const juce::StringArray& args);
}
