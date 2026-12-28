// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <map>
#include <set>
#include "Tokens.h"
#include "IconData.h"

namespace ez::ui {

// Lucide icon loader. Reads <assetRoot>/icons/lucide/<name>.svg (then the fallback root),
// tints "currentColor", caches the result. A missing file draws a visible "?" box and is counted.
class Icon {
public:
    static void setAssetRoot(const juce::File& root, const juce::File& fallbackRoot = {}) {
        state().root = root; state().fallback = fallbackRoot; state().cache.clear();
    }
    static int missingCount() { return int(state().missing.size()); }
    static std::set<juce::String> missingNames() { return state().missing; }
    static std::set<juce::String> fallbackNames() { return state().usedFallback; }
    static void resetCounters() { state().missing.clear(); state().usedFallback.clear(); }

    // Draws the icon centred inside `bounds`, keeping the 24x24 aspect.
    static void draw(juce::Graphics& g, const juce::String& name, juce::Rectangle<float> bounds, juce::Colour colour) {
        if (auto* d = drawable(name, colour)) { d->drawWithin(g, bounds, juce::RectanglePlacement::centred, 1.f); return; }
        auto r = bounds.reduced(bounds.getWidth() * 0.12f);
        g.setColour(colour); g.drawRect(r, 1.5f);
        g.setFont(juce::Font(r.getHeight() * 0.8f, juce::Font::bold));
        g.drawText("?", r.toNearestInt(), juce::Justification::centred);
    }

    // Image form: size in pixels (rendered at 2x so scaled drawing stays sharp).
    static juce::Image get(const juce::String& name, juce::Colour colour, int size) {
        juce::Image img(juce::Image::ARGB, size * 2, size * 2, true);
        juce::Graphics g(img);
        draw(g, name, juce::Rectangle<float>(0, 0, float(size * 2), float(size * 2)), colour);
        return img;
    }

private:
    struct State {
        juce::File root, fallback;
        std::map<juce::String, std::unique_ptr<juce::Drawable>> cache;
        std::set<juce::String> missing, usedFallback;
    };
    static State& state() { static State s; return s; }

    static juce::Drawable* drawable(const juce::String& name, juce::Colour colour) {
        auto& s = state();
        auto key = name + "|" + colour.toString();
        auto it = s.cache.find(key);
        if (it != s.cache.end()) return it->second.get();
        std::unique_ptr<juce::Drawable> d;
        for (int pass = 0; pass < 2 && !d; ++pass) {
            auto base = pass == 0 ? s.root : s.fallback;
            if (base == juce::File()) continue;
            auto f = base.getChildFile("icons").getChildFile("lucide").getChildFile(name + ".svg");
            if (pass == 1) f = base.getChildFile(name + ".svg");  // fallback root is the old flat lucide folder
            if (!f.existsAsFile()) continue;
            auto text = f.loadFileAsString().replace("currentColor", "#" + colour.toDisplayString(false));
            if (auto xml = juce::XmlDocument::parse(text)) d = juce::Drawable::createFromSVG(*xml);
            if (d && pass == 1) s.usedFallback.insert(name);
        }
        if (!d)   // built-in copy of the mixer icons (IconData.h)
            if (auto* svg = embeddedIconSvg(name))
                if (auto xml = juce::XmlDocument::parse(juce::String(svg).replace("currentColor", "#" + colour.toDisplayString(false)))) d = juce::Drawable::createFromSVG(*xml);
        if (!d) s.missing.insert(name);
        auto* raw = d.get();
        s.cache[key] = std::move(d);
        return raw;
    }
};

}  // namespace ez::ui
