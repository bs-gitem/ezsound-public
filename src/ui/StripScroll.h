// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Thin horizontal scroll bar under the strip row. `visibleFraction` 0..1 is the part of the row on screen;
// `position` 0..1 is where the thumb sits. Drag the thumb to scroll.
class StripScrollBar : public Stateful<juce::Component> {
public:
    std::function<void(float)> onPosition;
    StripScrollBar() { setTitle("Strip row scroll bar"); setWantsKeyboardFocus(false); }
    void setRange(float visibleFraction, float pos) { visible = juce::jlimit(0.05f, 1.f, visibleFraction); position = juce::jlimit(0.f, 1.f, pos); repaint(); }
    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat().reduced(0.f, 1.f);
        paintSurface(g, b, b.getHeight() * 0.5f, Level::well, tokens);
        auto thumb = thumbRect();
        fillRound(g, thumb, thumb.getHeight() * 0.5f, hot() ? tokens.edge : tokens.raised.brighter(0.3f));
    }
    void mouseDown(const juce::MouseEvent& e) override { move(e); }
    void mouseDrag(const juce::MouseEvent& e) override { move(e); }
private:
    float visible = 1.f, position = 0.f;
    juce::Rectangle<float> thumbRect() const {
        auto b = getLocalBounds().toFloat().reduced(0.f, 1.f);
        const float w = b.getWidth() * visible;
        return { b.getX() + (b.getWidth() - w) * position, b.getY(), w, b.getHeight() };
    }
    void move(const juce::MouseEvent& e) {
        const float room = float(getWidth()) * (1.f - visible);
        if (room <= 0.f) return;
        position = juce::jlimit(0.f, 1.f, (e.position.x - float(getWidth()) * visible * 0.5f) / room);
        repaint(); if (onPosition) onPosition(position);
    }
};

// Collapse tab at the right edge of the strip area: a small tab with a chevron. Open shows ">" (hide the side panel).
class CollapseTab : public Stateful<juce::Button> {
public:
    CollapseTab() : Stateful<juce::Button>("Collapse side panel") { setTitle("Collapse side panel"); setTooltip("Hide or show the side panel"); }
    void paintButton(juce::Graphics& g, bool, bool) override {
        auto b = getLocalBounds().toFloat();
        paintSurface(g, b, tokens.radiusLarge, Level::panel, tokens);
        paintHover(g, b, tokens.radiusLarge, fade(), tokens);
        const float s = float(tokens.px(22.f));
        Icon::draw(g, "chevron-right", juce::Rectangle<float>(s, s).withCentre(b.getCentre()), hot() ? tokens.textMain : tokens.textDim);
        if (focused()) paintFocusRing(g, b.reduced(1.f), tokens.radiusLarge, tokens);
    }
};

}  // namespace ez::ui
