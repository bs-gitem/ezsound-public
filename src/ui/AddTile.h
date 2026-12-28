// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// "+" tile at the end of the strip row. Adds a channel.
class AddTile : public Stateful<juce::Button> {
public:
    AddTile() : Stateful<juce::Button>("Add channel") { setTitle("Add channel"); setTooltip("Add channel"); }
    void paintButton(juce::Graphics& g, bool, bool down) override {
        auto b = getLocalBounds().toFloat().reduced(1.f);
        paintSurface(g, b, tokens.radiusLarge, Level::panel, tokens);
        if (isEnabled() && (hot() || down)) paintHover(g, b, tokens.radiusLarge, down ? 1.f : fade(), tokens);
        paintEdge(g, b, tokens.radiusLarge, hot() ? tokens.edge : tokens.raised, 1.f, tokens);
        const float s = float(tokens.px(22.f));
        Icon::draw(g, "plus", juce::Rectangle<float>(s, s).withCentre(b.getCentre()), hot() ? tokens.textMain : tokens.textDim);
        if (focused()) paintFocusRing(g, b, tokens.radiusLarge, tokens);
    }
};

}  // namespace ez::ui
