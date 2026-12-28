// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Coloured channel chip: text + colour (never colour alone). barIndex 0..3 uses Tokens::bar; -1 = neutral grey.
class Chip : public juce::Component {
public:
    Chip(const juce::String& text, int barIndex) : label(text), idx(barIndex) { setTitle("Channel " + text); setInterceptsMouseClicks(false, false); }
    Tokens tokens = Tokens::shell();
    void setTokens(const Tokens& t) { tokens = t; repaint(); }
    int idealWidth() const { return tokens.ui(tokens.fontBody).getStringWidth(label) + tokens.px(16.f); }
    juce::Colour fill() const { return idx < 0 ? tokens.raised : tokens.bar[juce::jlimit(0, 3, idx)]; }
    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat().reduced(1.f);
        fillRound(g, b, tokens.radiusSmall + 1.f, fill());
        drawText(g, label, b, tokens.bold(tokens.fontBody), textOn(fill(), tokens), juce::Justification::centred);
    }
private:
    juce::String label; int idx;
};

}  // namespace ez::ui
