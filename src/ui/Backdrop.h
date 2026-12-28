// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-082: the page background and the page title.
#pragma once
#include "MixerControls.h"

namespace ez::ui {

// Still art in one cached image. It is drawn again only for a new size, screen scale, theme, colour or variant.
class StillArt {
public:
    template <class Draw>
    void paint(juce::Graphics& g, juce::Rectangle<int> bounds, const Tokens& t, const juce::String& variant,
               juce::Image::PixelFormat format, Draw&& draw) {
        if (bounds.isEmpty()) return;
        const float pixels = g.getInternalContext().getPhysicalPixelScaleFactor();
        const auto wanted = t.id + "|" + bounds.toString() + "|" + juce::String(pixels) + "|" + juce::String(t.scale)
                          + "|" + t.colourKey() + "|" + variant;
        if (wanted != key) {
            key = wanted;
            image = juce::Image(format, juce::jmax(1, juce::roundToInt(float(bounds.getWidth()) * pixels)),
                                juce::jmax(1, juce::roundToInt(float(bounds.getHeight()) * pixels)), true);
            juce::Graphics art(image);
            art.addTransform(juce::AffineTransform::scale(pixels));
            draw(art, bounds.withZeroOrigin().toFloat());
        }
        g.drawImage(image, bounds.toFloat());
    }
private:
    juce::String key;
    juce::Image image;
};

// The still page background.
class Backdrop {
public:
    void paint(juce::Graphics& g, juce::Rectangle<int> bounds, const Tokens& t, int circuitTop = 0) {
        still.paint(g, bounds, t, juce::String(circuitTop), juce::Image::RGB,
                   [&t, circuitTop](juce::Graphics& art, juce::Rectangle<float> area) {
            art.fillAll(t.window);
            paintPattern(art, area, t, float(circuitTop));
        });
    }
private:
    StillArt still;
};

// Icon, large title and the short rule under them.
inline void paintPageTitle(juce::Graphics& g, const Tokens& t, const juce::String& icon, const juce::String& title,
                           juce::Rectangle<float> glyph, juce::Rectangle<float> text, juce::Rectangle<int> rule) {
    drawMixerGlyph(g, icon, glyph, t.teal);
    drawHeader(g, title, text, t, 42, t.textMain);
    g.setColour(t.teal);
    g.fillRect(rule);
}

}  // namespace ez::ui
