// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Round icon button for the left rail. Selected = teal ring. subIcon = the smaller 2nd-level size.
class RailButton : public Stateful<juce::Button> {
public:
    RailButton(const juce::String& accessibleName, const juce::String& iconName, bool subIcon = false)
        : Stateful<juce::Button>(accessibleName), icon(iconName), sub(subIcon) {
        setTitle(accessibleName); setTooltip(accessibleName);
        setClickingTogglesState(false);
    }
    int diameter() const { return tokens.px(sub ? float(tokens.railButton) * 0.7f : float(tokens.railButton)); }
    void setSelected(bool s) { setToggleState(s, juce::dontSendNotification); }

    void paintButton(juce::Graphics& g, bool, bool down) override {
        auto b = getLocalBounds().toFloat().reduced(2.f);
        const bool sel = getToggleState();
        auto fill = sel ? tokens.tealDeep.withMultipliedBrightness(0.55f) : tokens.panel;
        if (hot() || down) fill = hoverMix(fill, fade());
        paintDisc(g, b, fill, tokens);
        if (sel) { g.setColour(tokens.teal); g.drawEllipse(b.reduced(1.f), 3.f * tokens.scale); }
        else if (tokens.surface != Surface::neumorphic && tokens.surface != Surface::pixel) { g.setColour(tokens.raised); g.drawEllipse(b.reduced(1.f), 1.5f); }
        Icon::draw(g, icon, b.withSizeKeepingCentre(b.getWidth() * 0.52f, b.getHeight() * 0.52f),
                   isEnabled() ? (sel ? tokens.teal : tokens.textMain) : tokens.textDisabled);
        if (focused()) { g.setColour(tokens.focus); g.drawEllipse(b.expanded(1.f), tokens.focusWidth * tokens.scale); }
    }
private:
    juce::String icon; bool sub;
};

}  // namespace ez::ui
