// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-082 C: the upright meter of each theme, one channel side at a time. The strip banks use it, and so does
// every upright Cyberpunk or muted meter. Shapes come from the theme; colours come from tokens.
#pragma once
#include "Draw.h"

namespace ez::ui {

enum class BankMode { unlit, lit, muted };
struct BankColours { juce::Colour low, high, clip, off; };

inline BankColours bankColours(const Tokens& t, juce::Colour channel) {
    return {t.meterLow.interpolatedWith(channel, .21f), t.meterHigh, t.meterClip,
            t.meterOff.interpolatedWith(channel, .18f)};
}
// Cyberpunk: 15 cells up to -12 dBFS, 7 cells up to 0 dBFS, then the clip cell. level is 0..1 over -60..0 dBFS.
inline int cyberLit(float level) {
    constexpr float e = 1.e-4f;
    if (level >= 1.f - e) return 23;
    if (level >= .8f - e) return juce::jlimit(16, 22, 16 + int((level - .8f) / .2f * 7.f));
    return juce::jlimit(0, 15, int(std::ceil(level / .8f * 15.f - e)));
}
// Cells in one side; 0 = the theme draws one continuous shape.
inline int bankCells(const Tokens& t, juce::Rectangle<float> lane) {
    if (t.id == "cyberpunk") return 23;
    float pitch = 0.f;
    switch (t.meterStyle) {
        case MeterStyle::segmented: pitch = 7.f; break;
        case MeterStyle::blocks: pitch = 12.f; break;
        case MeterStyle::leafPips: case MeterStyle::wedges: pitch = 14.f; break;
        case MeterStyle::tallyLamps: pitch = t.pattern == BackdropPattern::tallyGrid ? 16.f : 17.f; break;
        case MeterStyle::runway: pitch = 9.f; break;
        case MeterStyle::solidGlow: case MeterStyle::smooth: case MeterStyle::trace: case MeterStyle::vuNeedle: return 0;
    }
    return juce::jmax(1, int(lane.getHeight() / (pitch * t.scale)));
}

inline void paintBankCell(juce::Graphics& g, juce::Rectangle<float> cell, const Tokens& t, bool muted) {
    const float s = t.scale;
    auto r = cell.withTrimmedTop(juce::jmin(2.f * s, cell.getHeight() * .3f));
    const bool lamps = t.meterStyle == MeterStyle::tallyLamps && t.pattern != BackdropPattern::tallyGrid;
    if (muted && !lamps) {   // a dash for every second cell is the muted shape
        g.fillRect(r.withSizeKeepingCentre(r.getWidth() * .85f, juce::jmin(2.f * s, r.getHeight())));
        return;
    }
    if (t.id == "cyberpunk") { g.fillRect(r); return; }
    switch (t.meterStyle) {
        case MeterStyle::blocks: {   // two columns of square pixels
            const float side = juce::jmin(r.getHeight(), (r.getWidth() - 3.f * s) * .5f);
            for (const float x : {r.getCentreX() - side - 1.5f * s, r.getCentreX() + 1.5f * s})
                g.fillRect(x, r.getCentreY() - side * .5f, side, side);
            break; }
        case MeterStyle::leafPips: {   // a pair of leaves
            for (const float way : {-1.f, 1.f}) {
                const juce::Point<float> c(r.getCentreX() + way * r.getWidth() * .18f, r.getCentreY());
                juce::Path leaf;
                leaf.addEllipse(juce::Rectangle<float>(r.getWidth() * .44f, r.getHeight() * .55f).withCentre(c));
                g.fillPath(leaf, juce::AffineTransform::rotation(-way * .5f, c.x, c.y));
            }
            break; }
        case MeterStyle::tallyLamps: {
            if (!lamps) {   // wide tally bars with a centre seam
                const float half = (r.getWidth() - 1.5f * s) * .5f;
                g.fillRect(r.withWidth(half)); g.fillRect(r.withTrimmedLeft(r.getWidth() - half));
                break;
            }
            const float d = juce::jmin(12.f * s, juce::jmin(r.getWidth(), r.getHeight()));
            const auto lamp = juce::Rectangle<float>(d, d).withCentre(r.getCentre());
            if (muted) g.drawEllipse(lamp.reduced(s), s); else g.fillEllipse(lamp);
            break; }
        case MeterStyle::wedges: {
            juce::Path p;
            p.addQuadrilateral(r.getX(), r.getBottom(), r.getX() + r.getWidth() * .25f, r.getY(),
                               r.getRight(), r.getY() + r.getHeight() * .35f, r.getRight(), r.getBottom());
            g.fillPath(p);
            break; }
        case MeterStyle::runway: {   // twin dashes
            const float w = r.getWidth() * .4f;
            g.fillRect(r.getX(), r.getY(), w, r.getHeight() * .8f);
            g.fillRect(r.getRight() - w, r.getY(), w, r.getHeight() * .8f);
            break; }
        case MeterStyle::segmented:   // thin dashed pillars
            g.fillRect(r.withSizeKeepingCentre(juce::jmin(9.f * s, r.getWidth()), r.getHeight())); break;
        case MeterStyle::solidGlow: case MeterStyle::smooth: case MeterStyle::trace: case MeterStyle::vuNeedle: break;
    }
}

// The themes with one continuous shape. `mirrored` is the left side: its needle pivots beside the fader.
inline void paintBankColumn(juce::Graphics& g, juce::Rectangle<float> lane, const Tokens& t, BankMode mode,
                            float level, const BankColours& c, bool mirrored) {
    const float s = t.scale, cx = lane.getCentreX(), top = lane.getBottom() - lane.getHeight() * level;
    const bool lit = mode == BankMode::lit, muted = mode == BankMode::muted;
    const auto ramp = [&] {
        g.setGradientFill(juce::ColourGradient(c.low, cx, lane.getBottom(), c.high, cx, lane.getY(), false));
    };
    const auto dashes = [&](juce::Point<float> a, juce::Point<float> b) {
        const float lengths[]{4.f * s, 5.f * s};
        g.drawDashedLine({a, b}, lengths, 2, 2.f * s);
    };
    if (t.meterStyle == MeterStyle::vuNeedle) {   // one quarter dial that fills the side
        const float way = mirrored ? -1.f : 1.f, rx = lane.getWidth() - 3.f * s, ry = lane.getHeight() - 6.f * s;
        const juce::Point<float> pivot(mirrored ? lane.getRight() - 2.f * s : lane.getX() + 2.f * s, lane.getBottom() - 3.f * s);
        const auto at = [&](float v, float reach) {
            const float a = v * juce::MathConstants<float>::halfPi;
            return juce::Point<float>(pivot.x + way * std::cos(a) * rx * reach, pivot.y - std::sin(a) * ry * reach);
        };
        if (lit) {
            g.setColour(level >= .8f ? c.clip : t.textMain);
            g.drawLine({pivot, at(level, .9f)}, 2.f * s);
            g.fillEllipse(juce::Rectangle<float>(5.f * s, 5.f * s).withCentre(pivot));
            return;
        }
        for (int i = 0; i <= 10; ++i) {
            g.setColour(i >= 8 ? c.clip : t.textDim);
            if (!muted || i % 2 == 0) g.drawLine({at(float(i) / 10.f, .92f), at(float(i) / 10.f, 1.f)}, 1.5f * s);
        }
        return;
    }
    if (t.meterStyle == MeterStyle::trace) {   // a plotted line that climbs with the level
        g.setColour(c.off);
        if (muted) { g.setColour(c.low); dashes({cx, lane.getBottom()}, {cx, lane.getY()}); return; }
        if (!lit) {
            g.fillRect(cx - .5f * s, lane.getY(), s, lane.getHeight());
            for (float y = lane.getBottom(); y >= lane.getY(); y -= 10.f * s) g.fillRect(lane.getX(), y - s, lane.getWidth(), s);
            return;
        }
        juce::Path p;
        p.startNewSubPath(cx, lane.getBottom());
        int k = 1;
        for (float y = lane.getBottom() - 9.f * s; y > top; y -= 9.f * s, ++k)
            p.lineTo(cx + (k % 2 ? 1.f : -1.f) * lane.getWidth() * (.12f + .2f * std::fmod(float(k) * .618f, 1.f)), y);
        p.lineTo(cx, top);
        g.setColour(level >= .8f ? c.high : c.low);
        g.strokePath(p, juce::PathStrokeType(2.f * s));
        return;
    }
    // smooth: tapered thermometer. solidGlow: a column with edge glow, or with an end disc (Arctic Dark).
    const bool thermometer = t.meterStyle == MeterStyle::smooth, disc = t.pattern == BackdropPattern::isobars;
    const float w = juce::jmin(lane.getWidth(), (thermometer ? 16.f : disc ? 10.f : 18.f) * s);
    const float bulb = thermometer ? juce::jmin(lane.getWidth(), 18.f * s) : 0.f;
    juce::Path shape;
    if (thermometer) {
        shape.addQuadrilateral(cx - w * .25f, lane.getBottom() - bulb * .5f, cx - w * .5f, lane.getY(),
                               cx + w * .5f, lane.getY(), cx + w * .25f, lane.getBottom() - bulb * .5f);
        shape.addEllipse(cx - bulb * .5f, lane.getBottom() - bulb, bulb, bulb);
        shape.setUsingNonZeroWinding(true);
    } else {
        shape.addRoundedRectangle(cx - w * .5f, lane.getY(), w, lane.getHeight(), disc ? w * .5f : 2.f * s);
    }
    if (muted) {
        g.setColour(c.low);
        for (const float x : {cx - w * .5f, cx + w * .5f}) dashes({x, lane.getBottom()}, {x, lane.getY()});
        return;
    }
    if (!lit) { g.setColour(c.off); g.fillPath(shape); return; }
    {
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(lane.withTop(thermometer ? juce::jmin(top, lane.getBottom() - bulb) : top).expanded(4.f * s, 0.f)
                               .getSmallestIntegerContainer());
        if (level > 0.f && !thermometer && !disc) {   // edge glow
            g.setColour(c.low.withAlpha(.25f));
            g.fillRoundedRectangle(cx - w * .5f - 3.f * s, lane.getY(), w + 6.f * s, lane.getHeight(), 5.f * s);
        }
        if (level > 0.f) {
            ramp(); g.fillPath(shape);
            if (!thermometer && !disc) { g.setColour(t.textMain.withAlpha(.6f)); g.fillRect(cx - w * .3f, lane.getY(), 2.f * s, lane.getHeight()); }
        }
    }
    if (disc && level > 0.f) {
        g.setColour(c.high);
        g.fillEllipse(juce::Rectangle<float>(15.f * s, 15.f * s)
                          .withCentre({cx, juce::jlimit(lane.getY() + 7.5f * s, lane.getBottom() - 7.5f * s, top)}));
    }
}

// One side of a meter. unlit: every cell or track, dim. lit: only what the level lights. muted: the dashed shape.
inline void paintBank(juce::Graphics& g, juce::Rectangle<float> lane, const Tokens& t, BankMode mode, float level,
                      bool clip, const BankColours& c, bool mirrored) {
    const int n = bankCells(t, lane);
    if (n == 0) {
        paintBankColumn(g, lane, t, mode, level, c, mirrored);
    } else {
        const bool cyber = t.id == "cyberpunk";
        const int lit = mode != BankMode::lit ? n : cyber ? cyberLit(level) : juce::roundToInt(level * float(n));
        const float pitch = lane.getHeight() / float(n);
        for (int i = 0; i < n; ++i) {
            const bool clipCell = clip && mode == BankMode::lit && i == n - 1;
            if ((i >= lit && !clipCell) || (mode == BankMode::muted && i % 2)) continue;
            const bool top = cyber ? i == 22 : i == n - 1;
            const bool high = cyber ? i >= 15 : float(i + 1) > .8f * float(n);
            g.setColour(mode == BankMode::unlit ? c.off : mode == BankMode::muted ? c.low
                        : clipCell || top ? c.clip : high ? c.high : c.low);
            paintBankCell(g, lane.withY(lane.getBottom() - pitch * float(i + 1)).withHeight(pitch), t, mode == BankMode::muted);
        }
        return;
    }
    if (clip && mode == BankMode::lit) { g.setColour(c.clip); g.fillRect(lane.withHeight(4.f * t.scale)); }
}

}  // namespace ez::ui
