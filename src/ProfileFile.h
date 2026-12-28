// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include "ChannelLabels.h"
#include "DevicePickerCore.h"
#include "PlaybackProfile.h"
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max
#include "mic/MicChain.h"
#include "mic/Sidetone.h"
#include "mix/ChannelEq.h"
#pragma pop_macro("max")
#pragma pop_macro("min")

namespace ez::profile {
constexpr int version = 3;
constexpr int maxBytes = 256 * 1024;

struct Settings {
    juce::var document;
    micchain::MicChainSettings mic;
};

inline bool parse(const juce::String& text, Settings& result)
{
    using namespace juce;
    if (text.getNumBytesAsUTF8() > maxBytes) return false;
    var document;
    if (!JSON::parse(text, document).wasOk() || !document.isObject() || !document["version"].isInt()) return false;
    const int revision = int(document["version"]);
    if (revision < 1 || revision > version) return false;
    const auto array = [&](const char* key, int count) {
        const auto value = document[key];
        return value.isArray() && value.size() == count;
    };
    if (!array("sources", 8) || !array("outputs", 6) ||
        !array("enabled", 48) || !array("gains", 48)) return false;
    for (auto key : {"sources", "outputs"})
        for (const auto& id : *document[key].getArray())
            if (!id.isString()) return false;
    if ((document.hasProperty("personal_b") && !document["personal_b"].isString()) ||
        (document.hasProperty("listen_b") && !document["listen_b"].isBool())) return false;
    for (int i = 0; i < 48; ++i) {
        const auto gain = document["gains"][i];
        if (!document["enabled"][i].isBool() || !gain.isInt() || int(gain) < 0 || int(gain) > 100) return false;
    }
    if (revision >= 2) {
        if (!array("mutes", 48) || !array("links", 8)) return false;
        for (auto key : {"mutes", "links"})
            for (const auto& flag : *document[key].getArray())
                if (!flag.isBool()) return false;
    }

    Settings next;
    if (revision == version) {
        ChannelLabels labels{File()};
        devices::Presets presets{File()};
        if (!labels.restore(document["channels"]) || !presets.restore(document["listeningPresets"]) ||
            !document["activeListeningPreset"].isString() ||
            (document["activeListeningPreset"].toString().isNotEmpty() &&
             presets.indexOf(document["activeListeningPreset"].toString()) < 0)) return false;
        for (auto key : {"micChain", "channelEq"})
            if (!document[key].isObject()) return false;
        mix::ChannelEqBankParams eq;
        if (!micchain::micChainFromJson(JSON::toString(document["micChain"], true).toStdString(), next.mic) ||
            !mix::channelEqFromJson(JSON::toString(document["channelEq"], true).toStdString(), eq)) return false;
    }
    if (document.hasProperty("playbackShape") && !playbackProfile::valid(document["playbackShape"]))
        return false;
    next.document = std::move(document);
    result = std::move(next);
    return true;
}

inline bool write(const juce::File& target, const juce::var& document)
{
    const auto text = juce::JSON::toString(document, false);
    Settings checked;
    if (!parse(text, checked)) return false;
    juce::TemporaryFile temporary(target);
    return temporary.getFile().replaceWithText(text) && temporary.overwriteTargetFileWithTemporary();
}
} // namespace ez::profile
