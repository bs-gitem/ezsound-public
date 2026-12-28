// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Card with an optional section title. Children are added by the owner.
class Panel : public juce::Component {
public:
    explicit Panel(const juce::String& heading = {}) : heading_(heading) { setTitle(heading.isEmpty() ? "Panel" : heading); setInterceptsMouseClicks(false, true); }
    Tokens tokens = Tokens::shell();
    void setTokens(const Tokens& t) { tokens = t; repaint(); }
    void setHeading(const juce::String& h) { heading_ = h; repaint(); }
    int headingHeight() const { return heading_.isEmpty() ? 0 : tokens.px(30.f); }
    juce::Rectangle<int> content() const { return getLocalBounds().withTrimmedTop(headingHeight()).reduced(tokens.px(8.f)); }
    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat().reduced(0.5f);
        paintSurface(g, b, tokens.radiusLarge, Level::panel, tokens);
        if (heading_.isNotEmpty())
            drawText(g, heading_, b.removeFromTop(float(headingHeight())).reduced(10.f * tokens.scale, 0.f),
                     tokens.bold(tokens.fontBody + 1.f), tokens.textMain);
    }
private:
    juce::String heading_;
};

// Side-panel header: "LIVE PROFILES" + arrow. Open shows a down arrow, collapsed a right arrow.
class PanelHeader : public Stateful<juce::Button> {
public:
    explicit PanelHeader(const juce::String& text) : Stateful<juce::Button>(text), label(text) {
        setTitle(text); setClickingTogglesState(true); setToggleState(true, juce::dontSendNotification);
        setTooltip("Show or hide " + text);
    }
    bool isOpen() const { return getToggleState(); }
    void setOpen(bool o) { setToggleState(o, juce::dontSendNotification); repaint(); }
    void paintButton(juce::Graphics& g, bool, bool) override {
        auto b = getLocalBounds().toFloat();
        paintSurface(g, b, 0.f, Level::window, tokens);
        paintHover(g, b, 0.f, fade(), tokens);
        drawHeader(g, label, b.withTrimmedLeft(12.f * tokens.scale).withTrimmedRight(trailing.isNotEmpty() ? 60.f * tokens.scale : 0.f), tokens, tokens.fontHeader + (big ? 3.f : 0.f), tokens.textMain);
        const float s = float(tokens.px(18.f));
        if (trailing.isNotEmpty())
            Icon::draw(g, trailing, juce::Rectangle<float>(s * 1.2f, s * 1.2f).withCentre({ b.getRight() - 46.f * tokens.scale, b.getCentreY() }), tokens.textDim);
        Icon::draw(g, isOpen() ? "chevron-down" : "chevron-left", juce::Rectangle<float>(s, s).withCentre({ b.getRight() - 16.f * tokens.scale, b.getCentreY() }), tokens.textDim);
        if (focused()) paintFocusRing(g, b.reduced(2.f), 2.f, tokens);
    }
    void setTrailingIcon(const juce::String& iconName) { trailing = iconName; repaint(); }
    void setBig(bool b) { big = b; repaint(); }
private:
    juce::String label, trailing; bool big = false;
};

}  // namespace ez::ui
