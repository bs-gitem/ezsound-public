#pragma once
#include <JuceHeader.h>
#include <map>
#include "../EZTheme.h"
#include "../DataFolder.h"
#include "../EZEdition.h"

// EZS-027: shared look for the console views (rail, strips, pages). View code only. No mixer state lives here.
// Colors follow the reference layout pictures (the reference layout).
namespace ez::shell {
namespace pal {
// EZS-030: the pages follow the current look. The Classic look reproduces the reference layout colours.
inline juce::Colour backdrop() { return juce::Colour(theme().background); }
inline juce::Colour railFill() { return juce::Colour(theme().sidebar); }
inline juce::Colour card()     { return juce::Colour(theme().surface); }
inline juce::Colour well()     { return juce::Colour(theme().input); }
inline juce::Colour edge()     { return juce::Colour(theme().border); }
inline juce::Colour text()     { return juce::Colour(theme().text); }
inline juce::Colour dim()      { return juce::Colour(theme().secondary); }
inline juce::Colour teal()     { return juce::Colour(theme().personal); }
inline juce::Colour red()      { return juce::Colour(0xffe5484d); }
inline juce::Colour green()    { return juce::Colour(0xff3ddc84); }
// Channel color bar under each strip header. Index = the rack artwork order mic, game, chat, music, system, browser, aux1, aux2.
inline juce::Colour channelBar(int artwork) {
    static const juce::uint32 colors[]{0xfff5ef1a, 0xfff5ef1a, 0xff1fd3d6, 0xffb61fe0, 0xff1fd3d6, 0xff1fdc72, 0xffff8a3d, 0xff5b8cff};
    return juce::Colour(colors[juce::jlimit(0, 7, artwork)]);
}
}

// One teal slider look for the lighting page.
struct TealSliderLook final : juce::LookAndFeel_V4 {
    void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height, float position, float, float,
                          juce::Slider::SliderStyle, juce::Slider& slider) override {
        const float cy = float(y) + float(height) * .5f;
        const juce::Rectangle<float> track(float(x), cy - 4.f, float(width), 8.f);
        g.setColour(pal::well());
        g.fillRoundedRectangle(track, 4.f);
        g.setColour(slider.isEnabled() ? pal::teal() : pal::dim());
        g.fillRoundedRectangle(track.withRight(position), 4.f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(position - 8.f, cy - 8.f, 16.f, 16.f);
        if (slider.hasKeyboardFocus(true)) {
            g.setColour(pal::teal());
            g.drawEllipse(position - 10.f, cy - 10.f, 20.f, 20.f, 1.5f);
        }
    }
};


// Persisted choices of the console pages. Stored beside appearance.json. Empty file = keep in memory only.
struct State {
    bool crossfade = true;
    juce::String deviceName;
    // Action ID -> chord text. Unresolved text stays here, visible and inactive, until the user edits or clears it.
    std::map<juce::String, juce::String> hotkeys;
    bool hotkeysEnabled = true;                    // the global Off switch for every shortcut
    std::vector<juce::String> gameExecutables;     // shortcuts pause while one of these has focus
    int hotkeyVersion = 0;                         // 0 = FxSound packed hotkeys not imported yet
    juce::File file;

    // The one place that says where console-settings.json lives. Both GUI hosts use it.
    // EZSOUND_DATA_DIR (an absolute path) redirects it, so tests never touch the real settings.
    static juce::File defaultFile() {
        return ::ezs::dataFolder().getChildFile("console-settings.json");
    }


    void load() {
        if (file == juce::File()) return;
        const auto v = juce::JSON::parse(file.loadFileAsString());
        if (!v.isObject()) return;
        if (v.getProperty("crossfade", true).isBool()) crossfade = bool(v.getProperty("crossfade", true));
        if (auto* keys = v.getProperty("hotkeys", {}).getDynamicObject())
            for (const auto& p : keys->getProperties()) hotkeys[p.name.toString()] = p.value.toString();
        if (v.getProperty("hotkeysEnabled", true).isBool()) hotkeysEnabled = bool(v.getProperty("hotkeysEnabled", true));
        hotkeyVersion = juce::jmax(0, int(v.getProperty("hotkeyVersion", 0)));
        gameExecutables.clear();
        if (auto* list = v.getProperty("gameExecutables", {}).getArray())
            for (const auto& name : *list) gameExecutables.push_back(name.toString());
    }
    bool save() const {
        if (file == juce::File()) return true;
        if (!file.getParentDirectory().createDirectory()) return false;
        auto* root = new juce::DynamicObject();
        juce::var doc(root);
        root->setProperty("crossfade", crossfade);
        auto* keys = new juce::DynamicObject();
        for (const auto& k : hotkeys) keys->setProperty(juce::Identifier(k.first), k.second);
        root->setProperty("hotkeys", juce::var(keys));
        root->setProperty("hotkeysEnabled", hotkeysEnabled);
        root->setProperty("hotkeyVersion", hotkeyVersion);
        juce::Array<juce::var> games;
        for (const auto& name : gameExecutables) games.add(name);
        root->setProperty("gameExecutables", juce::var(games));
        juce::TemporaryFile pending(file);
        return pending.getFile().replaceWithText(juce::JSON::toString(doc)) && pending.overwriteTargetFileWithTemporary();
    }
};
}
