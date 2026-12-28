// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <map>
#include <set>
#include "Tokens.h"

namespace ez::ui {

// Texture loader, the twin of Icon.h. Reads <assetRoot>/textures/<name>.png once and caches it.
// A missing file returns no image: the caller falls back to the flat fill. Every miss is counted.
class Texture {
public:
    static void setAssetRoot(const juce::File& root) { state().root = root; state().cache.clear(); }
    static int missingCount() { return int(state().missing.size()); }
    static std::set<juce::String> missingNames() { return state().missing; }
    static void resetCounters() { state().missing.clear(); }
    static const juce::StringArray& allNames() {
        static const juce::StringArray n{ "brushed-metal", "dot-grid", "scanlines", "grain-soft", "fader-track-ticks" };
        return n;
    }
    // No root = no file. A child of an empty File is a path on the root of the current drive, outside the app folder.
    static juce::File fileFor(const juce::String& name) {
        const auto& root = state().root;
        return root == juce::File() ? juce::File() : root.getChildFile("textures").getChildFile(name + ".png");
    }
    // True when the texture file loads. Counts a miss when it does not.
    static bool available(const juce::String& name) { return get(name).isValid(); }

    // Tiles the texture over `area` (clipped to the rounded rectangle) at the given opacity.
    static void tile(juce::Graphics& g, const juce::String& name, juce::Rectangle<float> area, float radius, float alpha) {
        auto img = get(name);
        if (!img.isValid()) return;  // fallback: nothing drawn, flat fill shows through
        juce::Graphics::ScopedSaveState s(g);
        juce::Path clip; clip.addRoundedRectangle(area, radius);
        g.reduceClipRegion(clip);
        g.setTiledImageFill(img, juce::roundToInt(area.getX()), juce::roundToInt(area.getY()), alpha);
        g.fillRect(area);
    }

private:
    struct State { juce::File root; std::map<juce::String, juce::Image> cache; std::set<juce::String> missing; };
    static State& state() { static State s; return s; }
    static juce::Image get(const juce::String& name) {
        auto& s = state();
        auto it = s.cache.find(name);
        if (it != s.cache.end()) { if (!it->second.isValid()) s.missing.insert(name); return it->second; }
        juce::Image img;
        const auto f = fileFor(name);
        if (f.existsAsFile()) img = juce::ImageFileFormat::loadFrom(f);
        if (!img.isValid()) s.missing.insert(name);
        s.cache[name] = img;
        return img;
    }
};

}  // namespace ez::ui
