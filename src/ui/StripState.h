// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-082 C: what one mixer strip is doing, and the pill that says it. Shape and text differ for every state.
#pragma once
#include "Draw.h"

namespace ez::ui {

// off is Personal only (a send with no route). unreadable: an app is there, its level cannot be read.
enum class StripState { playing, silent, muted, clip, noApp, unreadable, off };

inline const char* stripStateText(StripState s) {
    constexpr const char* text[]{"Playing", "Silent", "Muted", "CLIP", "No app", "Cannot read", "Off"};
    return text[int(s)];
}

inline juce::Font stripStateFont(const Tokens& t) { return t.ui(13).withHeight(juce::jmax(13.f, 13.f * t.scale)); }

inline void paintStatePill(juce::Graphics& g, juce::Rectangle<float> b, const Tokens& t, const ChannelColours& colours,
                           StripState state) {
    const float s = t.scale;
    const bool alarm = state == StripState::muted || state == StripState::clip;
    paintCutPanel(g, b, 6.f * s, colours.well, alarm ? t.meterClip : t.edge, s);
    const auto icon = juce::Rectangle<float>(10.f * s, 10.f * s).withCentre({b.getX() + 14.f * s, b.getCentreY()});
    g.setColour(alarm ? t.meterClip : state == StripState::noApp || state == StripState::unreadable ? t.textDim : colours.line);
    const auto line = [&](float x1, float y1, float x2, float y2) {
        g.drawLine(icon.getX() + x1 * s, icon.getY() + y1 * s, icon.getX() + x2 * s, icon.getY() + y2 * s, 1.6f * s);
    };
    switch (state) {
        case StripState::playing: line(2, 1, 9, 5); line(9, 5, 2, 9); line(2, 9, 2, 1); break;
        case StripState::silent: line(3, 1, 3, 9); line(7, 1, 7, 9); break;
        case StripState::muted: line(1, 9, 9, 1); break;
        case StripState::clip:
            line(5, 0, 10, 9); line(10, 9, 0, 9); line(0, 9, 5, 0); line(5, 3, 5, 6); line(5, 7, 5, 8);
            g.fillRect(juce::Rectangle<float>(8.f * s, 8.f * s).withCentre({b.getRight() - 12.f * s, b.getCentreY()}));
            break;
        case StripState::noApp: line(0, 5, 10, 5); break;
        case StripState::unreadable: line(2, 2, 5, 0); line(5, 0, 8, 2); line(8, 2, 5, 6); line(5, 8, 5, 10); break;
        case StripState::off: g.drawEllipse(icon.reduced(s), 1.6f * s); break;
    }
    drawText(g, stripStateText(state), b.withTrimmedLeft(24.f * s).withTrimmedRight(18.f * s), stripStateFont(t), t.textMain);
}

}  // namespace ez::ui
