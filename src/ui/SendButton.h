// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "../EZEdition.h"

namespace ez::ui {

// Personal / Audience send-mute button. Toggle state true = MUTED.
// Muted shows a red icon AND a slash (red never carries mute alone). Mute feedback is instant (no fade).
class SendButton : public Stateful<juce::Button> {
public:
    enum class Kind { personal, audience };
    explicit SendButton(Kind k, const juce::String& channelName = {})
        : Stateful<juce::Button>(channelName), kind(k) {
        setClickingTogglesState(true);
        setChannel(channelName);
    }
    void setChannel(const juce::String& channelName) {
        const auto base = juce::String("mute");
        setTitle(channelName.isEmpty() ? base : channelName + " " + base);
        setTooltip(getTitle());
    }
    void setMuted(bool m) { setToggleState(m, juce::dontSendNotification); repaint(); }
    bool isMuted() const { return getToggleState(); }

    void paintButton(juce::Graphics& g, bool, bool down) override {
        auto b = getLocalBounds().toFloat().reduced(2.f);
        const bool muted = isMuted(), off = !isEnabled();
        const bool lit = !off && (hot() || down);  // mute / hover change is instant
        paintSurface(g, b, tokens.radiusLarge, lit ? Level::raised : Level::well, tokens);
        if (!off && muted) strokeRound(g, b, tokens.radiusLarge, tokens.red, 1.5f);
        else paintEdge(g, b, tokens.radiusLarge, tokens.raised, 1.5f, tokens);
        auto ic = b.withSizeKeepingCentre(b.getWidth() * 0.58f, b.getHeight() * 0.58f);
        const auto col = off ? tokens.textDisabled : muted ? tokens.red : tokens.textMain;
        Icon::draw(g, kind == Kind::personal ? "headphones" : "radio", ic, col);
        if (muted) {
            g.setColour(off ? tokens.textDisabled : tokens.red);
            g.drawLine(ic.getX(), ic.getY(), ic.getRight(), ic.getBottom(), 2.5f * tokens.scale);
        }
        if (focused()) paintFocusRing(g, b, tokens.radiusLarge, tokens);
    }
private:
    Kind kind;
};

}  // namespace ez::ui
