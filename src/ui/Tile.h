// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Theme tile: picture area + label. Selected = bright border. With no picture it shows a "Theme preview" note.
class Tile : public Stateful<juce::Button> {
public:
    Tile(const juce::String& label, juce::Colour previewFill = {}) : Stateful<juce::Button>(label), text(label), preview(previewFill) {
        setTitle(label + " theme"); setTooltip(label); setToggleable(true); setClickingTogglesState(false);
    }
    void setPicture(const juce::Image& i) { picture = i; repaint(); }
    void setSelected(bool s) { setToggleState(s, juce::dontSendNotification); }
    void paintButton(juce::Graphics& g, bool, bool down) override {
        auto b = getLocalBounds().toFloat().reduced(1.f);
        const bool sel = getToggleState();
        paintSurface(g, b, tokens.radiusLarge, Level::panel, tokens);
        const float labelH = float(tokens.px(42.f));
        auto art = b.withTrimmedBottom(labelH).reduced(6.f * tokens.scale);
        if (picture.isValid()) { g.setColour(juce::Colours::black); g.drawImage(picture, art, juce::RectanglePlacement::centred); }
        else {
            fillRound(g, art, tokens.radius, preview == juce::Colour() ? tokens.well : preview);
            if (preview == juce::Colour())
                drawText(g, "Theme preview", art, tokens.ui(tokens.fontSmall), tokens.textDim, juce::Justification::centred);
        }
        auto label = b.removeFromBottom(labelH).reduced(6.f, 0.f);
        g.setColour(sel ? tokens.textMain : tokens.textDim);
        g.setFont(tokens.bold(tokens.fontBody));
        g.drawFittedText(text, label.toNearestInt(), juce::Justification::centred, 2, 1.f);
        paintHover(g, art, tokens.radius, fade(), tokens);
        if (sel) {
            const auto badge = art.removeFromTop(22.f*tokens.scale).removeFromRight(22.f*tokens.scale);
            fillRound(g,badge,4.f,tokens.teal);
            const auto mark=badge.reduced(5.f*tokens.scale);
            juce::Path check;
            check.startNewSubPath(mark.getX(),mark.getCentreY());
            check.lineTo(mark.getCentreX()-tokens.scale,mark.getBottom());
            check.lineTo(mark.getRight(),mark.getY());
            g.setColour(textOn(tokens.teal,tokens));
            g.strokePath(check,juce::PathStrokeType(2.f*tokens.scale));
        }
        const auto border = sel ? tokens.textMain : (hot() || down ? tokens.edge : tokens.raised);
        strokeRound(g, getLocalBounds().toFloat().reduced(1.f), tokens.radiusLarge, border, sel ? 3.f * tokens.scale : 1.5f);
        if (focused()) paintFocusRing(g, getLocalBounds().toFloat().reduced(2.f), tokens.radiusLarge, tokens);
    }
private:
    juce::String text; juce::Colour preview; juce::Image picture;
};

}  // namespace ez::ui
