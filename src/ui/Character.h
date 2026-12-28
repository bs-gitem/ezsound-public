// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <map>
#include <set>
#include "Tokens.h"

namespace ez::ui {

// 8-bit characters. One character per theme FAMILY, one animation set per LOOK (EZS-030, 12 looks, 10 characters).
// Every look has <artRoot>/animations/<look>/motion.json + atlas-16.png (from the art stage). The atlas already holds the
// look's own palette (day/light variants included) and the four events: idle, walk, muted, clip. This class only plays them.
//   idle  = loop      walk = loop (fader moves)      muted = plays once, holds "hold_frame"      clip = loop (alarm)
// The `frame` argument counts steps; a loop shows frame % frameCount. Nearest-neighbour scaling keeps the pixels square.
class Character {
public:
    enum class Pose { idle, walk, muted, clip };

    // One row per look. This is the ONLY place that binds a look to its character.
    struct Binding { const char* look; const char* character; };
    static const std::vector<Binding>& bindings() {
        static const std::vector<Binding> b{
            { "classic", "classic" }, { "neon-circuit", "courier" }, { "arctic-light", "hare" }, { "arctic-dark", "hare" },
            { "analog-day", "automaton" }, { "analog-night", "automaton" }, { "retro-arcade", "pig" },
            { "blueprint", "tortoise" }, { "forest-floor", "fox" }, { "broadcast", "switcher" }, { "paper-fold", "owl" },
            { "signal-yellow", "bee" }, { "cyberpunk", "courier" } };  // courier = placeholder until the Cyberpunk character is drawn (EZS-040)
        return b;
    }

    static void setArtRoot(const juce::File& root) { state().root = root; state().cache.clear(); state().missing.clear(); }
    static int missingCount() { return int(state().missing.size()); }
    static juce::StringArray missingNames() { juce::StringArray a; for (auto& m : state().missing) a.add(m); return a; }
    static const juce::StringArray& allIds() {
        static const juce::StringArray a = [] { juce::StringArray s; for (auto& b : bindings()) s.addIfNotAlreadyThere(b.character); return s; }();
        return a;
    }

    // The character id for a theme id, or empty when the theme has none.
    static juce::String idForTheme(const juce::String& themeId) {
        for (auto& b : bindings()) if (themeId == b.look) return b.character;
        return {};
    }
    static bool has(const juce::String& themeId) { return idForTheme(themeId).isNotEmpty(); }
    static juce::File motionFile(const juce::String& themeId) {
        const auto file = [](const juce::String& look) {
            return state().root.getChildFile("animations").getChildFile(look).getChildFile("motion.json");
        };
        if (file(themeId).existsAsFile()) return file(themeId);
        // A look with no art of its own (cyberpunk, EZS-040) borrows the art of another look bound to the same character.
        const auto mine = idForTheme(themeId);
        for (auto& b : bindings()) if (mine.isNotEmpty() && mine == b.character && file(b.look).existsAsFile()) return file(b.look);
        return file(themeId);
    }
    // Number of frames the look's atlas holds for a pose (0 when the motion file or atlas did not load).
    static int frameCount(const juce::String& themeId, Pose pose) {
        auto& m = motion(themeId);
        return m.image.isValid() ? int(m.events[int(pose)].frames.size()) : 0;
    }

    // Draws one 16x16 frame centred on `centre`. `scale` is the pixel multiplier (1 = 16 px tall). Returns false if nothing drawn.
    static bool draw(juce::Graphics& g, const juce::String& themeId, Pose pose, int frame, juce::Point<float> centre, float scale) {
        if (!has(themeId)) return false;
        auto& m = motion(themeId);
        if (!m.image.isValid()) return false;
        auto& ev = m.events[int(pose)];
        if (ev.frames.empty()) return false;
        const int n = int(ev.frames.size());
        const int idx = pose == Pose::muted ? juce::jlimit(0, n - 1, ev.hold) : ((frame % n) + n) % n;
        const float px = 16.f * scale;
        juce::Graphics::ScopedSaveState s(g);
        g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);  // nearest neighbour
        g.drawImage(m.image.getClippedImage(ev.frames[size_t(idx)]), juce::Rectangle<float>(px, px).withCentre(centre), juce::RectanglePlacement::stretchToFit);
        return true;
    }

private:
    struct Event { std::vector<juce::Rectangle<int>> frames; int hold = 0; };
    struct Motion { juce::Image image; Event events[4]; };
    struct State { juce::File root; std::map<juce::String, Motion> cache; std::set<juce::String> missing; };
    static State& state() { static State s; return s; }

    static Motion& motion(const juce::String& themeId) {
        auto& s = state();
        auto it = s.cache.find(themeId);
        if (it != s.cache.end()) return it->second;
        Motion m;
        const auto f = motionFile(themeId);
        auto json = juce::JSON::parse(f);
        const auto atlas = json.getProperty("atlas", {}).getProperty("file", {}).toString();
        if (atlas.isNotEmpty() && f.getParentDirectory().getChildFile(atlas).existsAsFile())
            m.image = juce::ImageFileFormat::loadFrom(f.getParentDirectory().getChildFile(atlas));
        static const char* names[4] = { "idle", "walk", "muted", "clip" };
        for (int i = 0; i < 4; ++i) {
            auto ev = json.getProperty("events", {}).getProperty(names[i], {});
            if (auto* arr = ev.getProperty("frames", {}).getArray())
                for (auto& fr : *arr)
                    if (auto* r = fr.getProperty("rect", {}).getArray(); r != nullptr && r->size() == 4)
                        m.events[i].frames.push_back({ int((*r)[0]), int((*r)[1]), int((*r)[2]), int((*r)[3]) });
            m.events[i].hold = int(ev.getProperty("hold_frame", 0));
        }
        if (!m.image.isValid()) s.missing.insert(themeId + " atlas");
        for (int i = 0; i < 4; ++i) if (m.events[i].frames.empty()) s.missing.insert(themeId + " " + names[i]);
        return s.cache[themeId] = m;
    }
};

}  // namespace ez::ui
