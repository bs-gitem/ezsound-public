// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Text button: "A", "B", "Mute", link button. Look follows Mode.
//  idle    = raised fill; active = green outline + green text; muted = red text with a slash bar;
//  linked  = teal outline + link icon; disabled = dim.
class PillButton : public Stateful<juce::Button> {
public:
    enum class Mode { idle, active, muted, linked };
    explicit PillButton(const juce::String& text, const juce::String& accessibleName = {}, const juce::String& iconName = {})
        : Stateful<juce::Button>(text), label(text), icon(iconName) {
        setTitle(accessibleName.isEmpty() ? text : accessibleName);
        setTooltip(getTitle());
    }
    void setMode(Mode m) { mode = m; setToggleState(m != Mode::idle, juce::dontSendNotification); repaint(); }
    Mode getMode() const { return mode; }
    void setLabel(const juce::String& t) { label = t; repaint(); }
    void setRadius(float r) { radiusOverride = r; repaint(); }
    void setFontSize(float h) { fontOverride = h; repaint(); }

    void paintButton(juce::Graphics& g, bool, bool down) override {
        auto b = getLocalBounds().toFloat().reduced(1.5f);
        const float rad = radiusOverride > 0.f ? radiusOverride : tokens.radius;
        paintSurface(g, b, rad, isEnabled() ? Level::raised : Level::panel, tokens);
        if (isEnabled() && (hot() || down)) paintHover(g, b, rad, down ? 1.f : fade(), tokens);
        juce::Colour text = isEnabled() ? tokens.textDim : tokens.textDisabled, edge = {};
        if (isEnabled()) switch (mode) {
            case Mode::active: edge = tokens.green; text = tokens.green; break;
            case Mode::muted:  edge = tokens.red;   text = tokens.textMain; break;
            case Mode::linked: edge = tokens.teal;  text = tokens.teal; break;
            default: break;
        }
        if (edge != juce::Colour()) strokeRound(g, b, rad, edge, 1.5f * tokens.scale);
        if (icon.isNotEmpty())
            Icon::draw(g, icon, b.withSizeKeepingCentre(b.getHeight() * 0.62f, b.getHeight() * 0.62f), text);
        else
            drawText(g, label, b, tokens.ui(fontOverride > 0.f ? fontOverride : tokens.fontBody), text, juce::Justification::centred);
        if (mode == Mode::muted && isEnabled()) {  // slash: red is never the only mute signal
            g.setColour(tokens.red);
            g.drawLine(b.getX() + 6.f, b.getBottom() - 6.f, b.getRight() - 6.f, b.getY() + 6.f, 2.f * tokens.scale);
        }
        if (focused()) paintFocusRing(g, b, rad, tokens);
    }
private:
    juce::String label, icon;
    Mode mode = Mode::idle;
    float radiusOverride = 0.f, fontOverride = 0.f;
};

}  // namespace ez::ui
