// SPDX-License-Identifier: AGPL-3.0-or-later
// Shared drawing helpers and the one base mixin every component uses. No component repeats this code.
#pragma once
#include <functional>
#include <cmath>
#include "Tokens.h"
#include "Motion.h"
#include "Icon.h"
#include "Texture.h"

namespace ez::ui {

// Picks the better of light/dark text for a coloured fill (chips never rely on colour alone).
inline juce::Colour textOn(juce::Colour bg, const Tokens& t) {
    // Best of: the normal text colour, pure white (needed on the magenta bar: 4.77 vs 4.05), near-black.
    juce::Colour best = t.textMain;
    for (auto c : { juce::Colours::white, juce::Colour(Tokens::contrastDark) })
        if (contrastRatio(c, bg) > contrastRatio(best, bg)) best = c;
    return best;
}

// `colour` moved toward the text colour only as far as it needs to read 4.5:1 on `back` (warning and status text).
inline juce::Colour readableOn(juce::Colour colour, juce::Colour back, const Tokens& t) {
    for (int step = 0; step <= 20; ++step) {
        const auto c = colour.interpolatedWith(t.textMain, float(step) / 20.f);
        if (contrastRatio(c, back) >= 4.5) return c;
    }
    return t.textMain;
}
// The unfilled track of a strip fader, under the filled part.
inline juce::Colour stripGroove(const Tokens& t, const ChannelColours& c) { return t.window.interpolatedWith(c.line, .15f); }
inline bool readsInWell(juce::Colour colour, const Tokens& t, const ChannelColours& c) {
    return contrastRatio(colour, stripGroove(t, c)) >= 3.0 && contrastRatio(colour, c.well) >= 3.0;
}
// The dark fader of a muted or no-app strip: up to 60% toward the well, as far as it keeps 3:1 on the groove and
// the well. A colour that is under 3:1 before any blend moves toward the text colour.
inline juce::Colour stripDimmed(juce::Colour colour, const Tokens& t, const ChannelColours& c) {
    for (int step = 30; step >= 0; --step) {
        const auto x = colour.interpolatedWith(c.well, .02f * float(step));
        if (readsInWell(x, t, c)) return x;
    }
    for (int step = 1; step <= 20; ++step) {
        const auto x = colour.interpolatedWith(t.textMain, float(step) / 20.f);
        if (readsInWell(x, t, c)) return x;
    }
    return t.textMain;
}
// The dark cap: where the theme draws an edge line that reads, the fill may take the whole 60%.
inline juce::Colour stripDimmedCap(juce::Colour fill, const Tokens& t, const ChannelColours& c) {
    return t.capOutlined && readsInWell(t.edge, t, c) ? fill.interpolatedWith(c.well, .6f) : stripDimmed(fill, t, c);
}

// ---- Drawing helpers ---------------------------------------------------------------------
inline void paintFocusRing(juce::Graphics& g, juce::Rectangle<float> b, float radius, const Tokens& t) {
    g.setColour(t.focus);
    g.drawRoundedRectangle(b.reduced(t.focusWidth * t.scale * .5f), radius, t.focusWidth * t.scale);
}
inline void fillRound(juce::Graphics& g, juce::Rectangle<float> b, float radius, juce::Colour fill) {
    g.setColour(fill); g.fillRoundedRectangle(b, radius);
}
inline void strokeRound(juce::Graphics& g, juce::Rectangle<float> b, float radius, juce::Colour c, float w) {
    g.setColour(c); g.drawRoundedRectangle(b.reduced(w * 0.5f), radius, w);
}
inline juce::Colour comboBoxHintColour(const Tokens& t, bool enabled) {
    return enabled ? t.textDim.interpolatedWith(t.textMain, .5f)
                   : t.textMain.withMultipliedAlpha(.5f);
}
inline juce::Colour ezs041Accent(const Tokens& t) {
    return t.id == "cyberpunk" ? t.glow : t.accent;
}
inline juce::Colour ezs041ControlFill(const Tokens& t, juce::Colour base, juce::Colour accent,
                                      bool enabled, float hover, bool pressed) {
    if (!enabled) return t.well;
    if (pressed) return base.interpolatedWith(accent, .20f);
    return base.interpolatedWith(t.textMain, .12f * hover);
}
inline void paintEzs041Selection(juce::Graphics& g, juce::Rectangle<float> b,
                                 const Tokens& t, juce::Colour accent, bool selected, bool focused) {
    const float s = t.scale;
    const auto radius = juce::jmin(t.radius * s, juce::jmin(b.getWidth(), b.getHeight()) * .5f);
    if (selected) {
        if (t.id == "cyberpunk") {
            constexpr float alpha[] {.30f, .16f, .08f};
            for (int i = 2; i >= 0; --i) {
                const float offset = 2.f * float(i + 1) * s;
                if (b.getWidth() > 2.f * offset && b.getHeight() > 2.f * offset)
                    strokeRound(g, b.reduced(offset), juce::jmax(0.f,radius-offset), accent.withAlpha(alpha[i]), s);
            }
        }
        strokeRound(g, b, radius, accent, 2.f * s);
    }
    if (focused)
        strokeRound(g, b.reduced(selected ? 2.f * s : 0.f), radius, t.focus, 2.f * s);
}
inline void drawText(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> b, juce::Font f,
                     juce::Colour c, juce::Justification j = juce::Justification::centredLeft) {
    g.setColour(c); g.setFont(f);
    g.drawText(s, b.toNearestInt(), j, true);  // true = ellipsis when too long
}
inline juce::Colour hoverMix(juce::Colour base, float amount) { return base.brighter(0.18f * amount); }

// =================================================================================================
// THEME STYLE HELPERS (EZS-030). This is the ONE place that switches on Tokens::surface, meterStyle,
// capStyle, readoutStyle and headerFont. Components call these helpers and never branch on a theme.
// =================================================================================================
enum class Level { window, panel, raised, well };
inline juce::Colour levelFill(const Tokens& t, Level l) {
    switch (l) { case Level::window: return t.window; case Level::panel: return t.panel;
                 case Level::raised: return t.raised; default: return t.well; }
}
inline bool isLightTheme(const Tokens& t) { return relLuminance(t.panel) > 0.35; }

inline void paintScrew(juce::Graphics& g, juce::Point<float> c, float r, const Tokens& t) {
    g.setColour(t.raised.darker(0.5f)); g.fillEllipse(juce::Rectangle<float>(r * 2.f, r * 2.f).withCentre(c));
    g.setColour(t.edge.withAlpha(0.8f)); g.drawEllipse(juce::Rectangle<float>(r * 2.f, r * 2.f).withCentre(c), 1.f);
    g.setColour(t.textMain.withAlpha(0.55f)); g.drawLine(c.x - r * 0.6f, c.y - r * 0.4f, c.x + r * 0.6f, c.y + r * 0.4f, 1.2f);
}

// Rectangle with the chosen corners cut at 45 degrees (paper and powder-coat looks).
inline juce::Path chamferPath(juce::Rectangle<float> b, float c, bool tl, bool tr, bool br, bool bl) {
    c = juce::jmin(c, juce::jmin(b.getWidth(), b.getHeight()) * 0.4f);
    juce::Path p;
    p.startNewSubPath(b.getX() + (tl ? c : 0.f), b.getY());
    p.lineTo(b.getRight() - (tr ? c : 0.f), b.getY());
    if (tr) p.lineTo(b.getRight(), b.getY() + c);
    p.lineTo(b.getRight(), b.getBottom() - (br ? c : 0.f));
    if (br) p.lineTo(b.getRight() - c, b.getBottom());
    p.lineTo(b.getX() + (bl ? c : 0.f), b.getBottom());
    if (bl) p.lineTo(b.getX(), b.getBottom() - c);
    p.lineTo(b.getX(), b.getY() + (tl ? c : 0.f));
    if (tl) p.lineTo(b.getX() + c, b.getY());
    p.closeSubPath();
    return p;
}
// ---- EZS-082 shared art: cut-corner panels, circuit traces, the two-ring focus frame -------------
inline juce::Path cutPath(juce::Rectangle<float> b, float cut) { return chamferPath(b, cut, true, true, true, true); }
inline void paintCutPanel(juce::Graphics& g, juce::Rectangle<float> b, float cut, juce::Colour fill, juce::Colour edge, float width) {
    const auto p = cutPath(b.reduced(width * .5f), cut);
    g.setColour(fill); g.fillPath(p);
    g.setColour(edge); g.strokePath(p, juce::PathStrokeType(width));
}
// A strip or card in one channel's colour.
inline void paintTintedPanel(juce::Graphics& g, juce::Rectangle<float> b, const Tokens& t, Channel channel) {
    const auto& c = t.channel(channel);
    paintCutPanel(g, b, 14.f * t.scale, c.face, c.line.withAlpha(.75f), 1.5f * t.scale);
}
// One trace: a run, a 45 degree step, a shorter run and a round end. A negative length runs left.
inline void paintCircuitTrace(juce::Graphics& g, juce::Point<float> from, float length, float step, juce::Colour c, float scale) {
    const float way = length < 0.f ? -1.f : 1.f, rise = std::abs(step);
    juce::Path p; p.startNewSubPath(from);
    p.lineTo(from.x + length * .65f, from.y);
    p.lineTo(from.x + length * .65f + way * rise, from.y + step);
    const juce::Point<float> end(from.x + length, from.y + step);
    p.lineTo(end);
    g.setColour(c); g.strokePath(p, juce::PathStrokeType(1.5f * scale));
    g.drawEllipse(juce::Rectangle<float>(5.f * scale, 5.f * scale).withCentre(end.translated(way * 2.5f * scale, 0.f)), 1.2f * scale);
}
// A row of traces in the channel colours across `area`. The same area always gives the same picture.
inline void paintCircuitTraces(juce::Graphics& g, juce::Rectangle<float> area, const Tokens& t, float alpha) {
    const float s = t.scale, pitch = juce::jmin(330.f * s, area.getWidth() * 1.25f);
    const float step = juce::jmin(area.getHeight() - 5.f * s, 9.f * s);
    int i = 0;
    for (float x = area.getX(); x < area.getRight(); x += pitch, ++i)
        for (int line = 0; line < 2; ++line)
            paintCircuitTrace(g, { x + float(line) * 6.f * s, area.getY() + float(line) * 4.f * s + 1.f }, pitch * .8f, step,
                              t.channels[size_t(i * 2 + 1) % t.channels.size()].line.withAlpha(line ? alpha * .5f : alpha), s);
}
// Traces in the free room of a card (circuit theme only). `area` holds no text.
inline void paintCardTraces(juce::Graphics& g, juce::Rectangle<float> area, const Tokens& t) {
    const float s = t.scale;
    if (t.pattern != BackdropPattern::circuits || area.getWidth() < 80.f * s || area.getHeight() < 20.f * s) return;
    paintCircuitTraces(g, area.withHeight(16.f * s).withTrimmedRight(8.f * s), t, .55f);
}
// Scale ticks beside the meter sides and two corner traces in a meter well (circuit theme only).
// `top` and `bottom` are the ends of the fader travel.
inline void paintWellMarks(juce::Graphics& g, juce::Rectangle<float> b, float top, float bottom, juce::Colour c, const Tokens& t) {
    if (t.pattern != BackdropPattern::circuits) return;
    const float s = t.scale;
    g.setColour(c.withAlpha(.45f));
    for (int i = 0; i <= 8; ++i) {
        const float y = top + (bottom - top) * float(i) / 8.f, len = (i % 4 ? 2.f : 4.f) * s;
        g.fillRect(b.getX() + 2.f * s, y, len, s);
        g.fillRect(b.getRight() - 2.f * s - len, y, len, s);
    }
    juce::Path p;
    p.startNewSubPath(b.getX() + 3.f * s, b.getY() + 22.f * s);
    p.lineTo(b.getX() + 3.f * s, b.getY() + 11.f * s);
    p.lineTo(b.getX() + 10.f * s, b.getY() + 4.f * s);
    p.lineTo(b.getX() + 18.f * s, b.getY() + 4.f * s);
    p.startNewSubPath(b.getRight() - 3.f * s, b.getBottom() - 22.f * s);
    p.lineTo(b.getRight() - 3.f * s, b.getBottom() - 11.f * s);
    p.lineTo(b.getRight() - 10.f * s, b.getBottom() - 4.f * s);
    p.lineTo(b.getRight() - 18.f * s, b.getBottom() - 4.f * s);
    g.strokePath(p, juce::PathStrokeType(1.5f * s));
}
// Background ink: the window moved toward the edge colour, only as far as page text on it stays 4.5:1.
inline juce::Colour patternInk(const Tokens& t, float amount) {
    for (; amount > .01f; amount -= .02f) {
        const auto ink = t.window.interpolatedWith(t.edge, amount);
        if (contrastRatio(t.textMain, ink) >= 4.5 && contrastRatio(t.textDim, ink) >= 4.5) return ink;
    }
    return t.window;
}
// The page background art of the theme, for the still Backdrop image. The same bounds give the same picture.
inline void paintPattern(juce::Graphics& g, juce::Rectangle<float> b, const Tokens& t, float circuitTop = 0.f) {
    const float s = t.scale, x0 = b.getX(), y0 = b.getY(), x1 = b.getRight(), y1 = b.getBottom(), w = b.getWidth(), h = b.getHeight();
    if (w <= 0.f || h <= 0.f || s <= 0.f) return;
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(b.toNearestInt());
    g.setColour(patternInk(t, .28f));
    const auto stroke = [&](const juce::Path& p, float width) { g.strokePath(p, juce::PathStrokeType(width * s)); };
    const auto line = [&](float ax, float ay, float bx, float by) { g.drawLine(ax, ay, bx, by, s); };
    switch (t.pattern) {
    case BackdropPattern::circuits: {
        const float band = 16.f * s;
        paintCircuitTraces(g, b.withTrimmedTop(juce::jmax(72.f * s, circuitTop)).withHeight(band), t, .55f);
        paintCircuitTraces(g, b.removeFromBottom(band), t, .55f);
        break; }
    case BackdropPattern::pixelTiles: {
        int row = 0;
        for (float y = y0 + 8.f * s; y < y1; y += 32.f * s, ++row)
            for (float x = x0 + (row % 2 ? 28.f : 4.f) * s; x < x1; x += 48.f * s) g.fillRect(x, y, 8.f * s, 8.f * s);
        break; }
    case BackdropPattern::verticalBrush: {
        int i = 0;
        for (float x = x0; x < x1; x += 4.f * s, ++i) {
            const float top = y0 + float((i * 53) % 97) * s;
            for (float y = top - 97.f * s; y < y1; y += 160.f * s) line(x, y, x, y + float(60 + (i * 31) % 80) * s);
        }
        break; }
    case BackdropPattern::iceFacets: {
        const float pitch = 56.f * s, lean = h * .58f;
        for (float y = y0 + pitch; y < y1; y += pitch) line(x0, y, x1, y);
        for (float x = x0 - lean; x < x1 + lean; x += pitch * 1.16f) {
            line(x, y0, x + lean, y1);
            line(x, y0, x - lean, y1);
        }
        break; }
    case BackdropPattern::draftingGraph: {
        int i = 0;
        for (float x = x0; x < x1; x += 12.f * s, ++i) g.fillRect(x, y0, (i % 5 ? 1.f : 2.f) * s, h);
        i = 0;
        for (float y = y0; y < y1; y += 12.f * s, ++i) g.fillRect(x0, y, w, (i % 5 ? 1.f : 2.f) * s);
        break; }
    case BackdropPattern::tallyGrid: {
        int row = 0;
        for (float y = y0 + 6.f * s; y < y1; y += 24.f * s, ++row)
            for (float x = x0 + (row % 2 ? 24.f : 0.f) * s; x < x1; x += 48.f * s) g.fillRect(x, y, 18.f * s, 4.f * s);
        break; }
    case BackdropPattern::growthRings: {
        const juce::Point<float> heart(x0 + w * .12f, y0 + h * .55f);
        const float reach = std::sqrt(w * w + h * h);
        int i = 0;
        for (float r = 20.f * s; r < reach; r += 14.f * s, ++i)
            g.drawEllipse(juce::Rectangle<float>(r * 2.4f + float(i % 3) * 5.f * s, r * 1.6f).withCentre(heart.translated(float(i % 4) * 3.f * s, 0.f)), s);
        break; }
    case BackdropPattern::hazardChevrons: {
        const float band = 16.f * s;
        for (const float y : { y0, y1 - band })
            for (float x = x0 - band; x < x1; x += band * 2.f) {
                juce::Path p;
                p.addQuadrilateral(x, y, x + band, y, x + band * 2.f, y + band, x + band, y + band);
                g.fillPath(p);
            }
        break; }
    case BackdropPattern::perforations: {
        int row = 0;
        for (float y = y0 + 6.f * s; y < y1; y += 14.f * s, ++row)
            for (float x = x0 + (row % 2 ? 15.f : 6.f) * s; x < x1; x += 18.f * s) g.fillEllipse(x, y, 3.f * s, 3.f * s);
        break; }
    case BackdropPattern::orthogonalBuses: {
        int i = 0;
        for (float x = x0 + 20.f * s; x < x1; x += 44.f * s, ++i) {
            const float turn = y0 + h * float(1 + (i * 3) % 7) / 9.f, side = (i % 2 ? 14.f : -14.f) * s;
            juce::Path p;
            p.startNewSubPath(x, y0);
            p.lineTo(x, turn);
            p.lineTo(x + side, turn);
            p.lineTo(x + side, y1);
            stroke(p, 1.f);
            g.fillRect(x - 2.f * s, turn - 2.f * s, 5.f * s, 5.f * s);
        }
        break; }
    case BackdropPattern::isobars: {
        for (float x = x0 - 80.f * s; x < x1 + 80.f * s; x += 64.f * s) {
            juce::Path p;
            p.startNewSubPath(x, y0);
            p.cubicTo(x + 70.f * s, y0 + h * .3f, x - 60.f * s, y0 + h * .65f, x + 24.f * s, y1);
            stroke(p, 1.2f);
        }
        break; }
    case BackdropPattern::horizontalBrush: {
        int i = 0;
        for (float y = y0; y < y1; y += 4.f * s, ++i) {
            const float left = x0 + float((i * 53) % 97) * s;
            for (float x = left - 97.f * s; x < x1; x += 260.f * s) line(x, y, x + float(90 + (i * 31) % 150) * s, y);
        }
        break; }
    case BackdropPattern::foldSeams: {
        const float fold = 36.f * s;
        for (float x = x0 - h; x < x1; x += 150.f * s) {
            juce::Path p;
            p.addQuadrilateral(x, y0, x + fold, y0, x + fold + h, y1, x + h, y1);
            g.fillPath(p);
            line(x + fold + 8.f * s, y0, x + fold + 8.f * s + h, y1);
        }
        break; }
    }
}
// The strip surface of the theme, tinted with one channel's colours. Returns the outline, so a caller can
// clip to it or draw a state line along it. textMain and textDim stay readable on the face. Classic draws a
// t.raised name plate over the top 34 px: put textMain there.
inline juce::Path paintStripSurface(juce::Graphics& g, juce::Rectangle<float> b, const Tokens& t, const ChannelColours& c) {
    const float s = t.scale, w = 1.5f * s;
    const auto r = b.reduced(w * .5f);
    const auto edge = c.line.withAlpha(.75f);
    // Shading goes away from the text colour, so text and meters only gain contrast.
    const auto away = relLuminance(t.textMain) > .4 ? juce::Colours::black : juce::Colours::white;
    const auto shade = c.face.interpolatedWith(away, .22f);
    juce::Path p;
    const auto face = [&](juce::Colour top, juce::Colour bottom) {
        g.setGradientFill(juce::ColourGradient(top, r.getX(), r.getY(), bottom, r.getX(), r.getBottom(), false));
        g.fillPath(p);
        g.setColour(edge); g.strokePath(p, juce::PathStrokeType(w));
    };
    const auto rim = [&](float inset, float radius, juce::Colour colour) {
        strokeRound(g, r.reduced(inset * s), juce::jmax(0.f, radius), colour, s);
    };
    const auto corners = [&](float inset) {
        const auto in = r.reduced(inset * s);
        return std::array<juce::Point<float>, 4>{ in.getTopLeft(), in.getTopRight(), in.getBottomLeft(), in.getBottomRight() };
    };
    switch (t.pattern) {
    case BackdropPattern::circuits:  // beveled alloy plate
        p = cutPath(r, 14.f * s); face(c.face, c.face);
        // One trace down each side margin, below the heading. A low card has no room for it.
        if (r.getHeight() > 140.f * s) {
            g.setColour(c.line.withAlpha(.55f));
            for (const float way : { 1.f, -1.f }) {
                const float x = (way > 0.f ? r.getX() : r.getRight()) + way * 3.5f * s;
                const float from = r.getY() + 60.f * s, to = r.getBottom() - 20.f * s, turn = (from + to) * .5f;
                juce::Path trace;
                trace.startNewSubPath(x, from);
                trace.lineTo(x, turn);
                trace.lineTo(x + way * 2.5f * s, turn + 2.5f * s);
                trace.lineTo(x + way * 2.5f * s, to);
                g.strokePath(trace, juce::PathStrokeType(1.2f * s));
                g.fillEllipse(juce::Rectangle<float>(4.f * s, 4.f * s).withCentre({ x + way * 2.5f * s, to }));
            }
        }
        break;
    case BackdropPattern::pixelTiles: {  // stepped cabinet
        const float n = 4.f * s;
        p.startNewSubPath(r.getX(), r.getY());
        p.lineTo(r.getRight(), r.getY());
        for (const auto& q : { juce::Point<float>(r.getRight(), r.getBottom() - n * 2.f), { r.getRight() - n, r.getBottom() - n * 2.f },
                               { r.getRight() - n, r.getBottom() - n }, { r.getRight() - n * 2.f, r.getBottom() - n },
                               { r.getRight() - n * 2.f, r.getBottom() }, { r.getX() + n * 2.f, r.getBottom() },
                               { r.getX() + n * 2.f, r.getBottom() - n }, { r.getX() + n, r.getBottom() - n },
                               { r.getX() + n, r.getBottom() - n * 2.f }, { r.getX(), r.getBottom() - n * 2.f } })
            p.lineTo(q);
        p.closeSubPath();
        face(c.face, shade);
        g.setColour(c.line); g.fillRect(r.getX() + n * 2.f, r.getY(), r.getWidth() - n * 4.f, 3.f * s);
        break; }
    case BackdropPattern::verticalBrush:  // screwed bronze plate
    case BackdropPattern::horizontalBrush:  // riveted faceplate
        p.addRoundedRectangle(r, t.radiusSmall * s);
        face(c.face, shade);
        for (const auto& q : corners(8.f)) paintScrew(g, q, 3.f * s, t);
        break;
    case BackdropPattern::iceFacets:  // raised porcelain
        p.addRoundedRectangle(r, t.radiusLarge * s);
        juce::DropShadow(juce::Colours::black.withAlpha(.18f), juce::roundToInt(6.f * s), { 0, juce::roundToInt(3.f * s) }).drawForPath(g, p);
        face(shade, c.face);
        rim(3.f, (t.radiusLarge - 3.f) * s, juce::Colours::white.withAlpha(.8f));
        break;
    case BackdropPattern::isobars:  // soft recessed slate
        p.addRoundedRectangle(r, t.radiusLarge * s);
        face(shade, c.face);
        rim(3.f, (t.radiusLarge - 3.f) * s, juce::Colours::black.withAlpha(.4f));
        break;
    case BackdropPattern::draftingGraph: {  // square liner with corner marks
        p.addRectangle(r);
        face(c.face, shade);
        const float tick = 4.f * s;
        g.setColour(t.textMain);
        for (const auto& q : corners(7.f)) {
            g.drawLine(q.x - tick, q.y, q.x + tick, q.y, s);
            g.drawLine(q.x, q.y - tick, q.x, q.y + tick, s);
        }
        break; }
    case BackdropPattern::tallyGrid:  // framed switcher bay
        p.addRoundedRectangle(r, t.radius * s);
        face(c.face, shade);
        rim(4.f, t.radius * s, t.edge);
        break;
    case BackdropPattern::growthRings:  // rounded wood inset
        p.addRoundedRectangle(r, t.radius * s);
        face(c.face, shade);
        rim(4.f, (t.radius - 4.f) * s, edge);
        break;
    case BackdropPattern::hazardChevrons: {  // clipped powder enamel
        p = cutPath(r, 8.f * s);
        face(c.face, shade);
        // The stripes stay above the strip name.
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(p);
        const float high = 6.f * s;
        g.setColour(t.textMain.withAlpha(.85f));
        for (float x = r.getX(); x < r.getRight(); x += high * 2.f) {
            juce::Path q;
            q.addQuadrilateral(x, r.getY(), x + high, r.getY(), x + high * 2.f, r.getY() + high, x + high, r.getY() + high);
            g.fillPath(q);
        }
        break; }
    case BackdropPattern::perforations:  // satin fascia with a name plate
        p.addRoundedRectangle(r, t.radius * s);
        face(c.face, shade);
        g.setColour(t.raised);
        g.fillRoundedRectangle(r.reduced(6.f * s).withHeight(juce::jmin(28.f * s, r.getHeight() * .25f)), t.radiusSmall * s);
        break;
    case BackdropPattern::orthogonalBuses:  // inset glass rim
        p.addRoundedRectangle(r, t.radius * s);
        face(c.face, shade);
        rim(3.f, (t.radius - 2.f) * s, c.line.withAlpha(.35f));
        break;
    case BackdropPattern::foldSeams: {  // offset paper layers
        const float fold = 12.f * s;
        const auto sheet = r.withTrimmedRight(3.f * s).withTrimmedBottom(3.f * s);
        g.setColour(shade.interpolatedWith(c.line, .2f)); g.fillRect(sheet.translated(3.f * s, 3.f * s));
        p = chamferPath(sheet, fold, false, true, false, false);
        face(c.face, shade);
        juce::Path flap;
        flap.addTriangle(sheet.getRight() - fold, sheet.getY(), sheet.getRight() - fold, sheet.getY() + fold,
                         sheet.getRight(), sheet.getY() + fold);
        g.setColour(c.header); g.fillPath(flap);
        g.setColour(edge); g.strokePath(flap, juce::PathStrokeType(s));
        break; }
    }
    return p;
}
// Keyboard focus: an outer ring in textMain and a dark gap inside it.
inline void paintFocusFrame(juce::Graphics& g, juce::Rectangle<float> b, float cut, const Tokens& t) {
    const float w = 2.f * t.scale;
    g.setColour(t.textMain); g.strokePath(cutPath(b.reduced(w * .5f), cut), juce::PathStrokeType(w));
    g.setColour(t.window); g.strokePath(cutPath(b.reduced(w * 1.5f), cut), juce::PathStrokeType(w));
}

// Short deterministic strokes (paper fibres, wood grain) so a picture is the same on every run.
inline void scatterLines(juce::Graphics& g, juce::Rectangle<float> b, int count, float len, juce::Colour c, float seed) {
    juce::uint32 st = juce::uint32(b.getX() * 7.f + b.getY() * 13.f + seed * 1009.f) * 2654435761u + 12345u;
    auto rnd = [&] { st = st * 1664525u + 1013904223u; return float(st >> 8) / float(1 << 24); };
    g.setColour(c);
    for (int i = 0; i < count; ++i) {
        const float x = b.getX() + rnd() * b.getWidth(), y = b.getY() + rnd() * b.getHeight(), a = (rnd() - 0.5f) * 1.4f, l = len * (0.4f + rnd());
        g.drawLine(x, y, x + std::cos(a) * l, y + std::sin(a) * l, 0.8f);
    }
}

// The App levels cards use vector marks for their panel trim.
inline void paintPanelTrim(juce::Graphics& g, juce::Rectangle<float> b, const Tokens& t) {
    switch (t.panelTrim) {
    case PanelTrim::circuit:
        for (int i = 3; i >= 1; --i)
            strokeRound(g, b.reduced(3.f), 10.f, t.glow.withAlpha(.12f), float(i) * 2.f);
        strokeRound(g, b.reduced(3.f), 10.f, t.glow.withAlpha(.65f), 1.f);
        break;
    case PanelTrim::brushed:
        scatterLines(g, b.reduced(12.f), juce::roundToInt(b.getWidth() * b.getHeight() / 460.f),
                     8.f, t.glow.withAlpha(.12f), 17.f);
        break;
    case PanelTrim::tally:
        fillRound(g, {b.getRight() - 40.f, b.getY() + 7.f, 24.f, 3.f}, 1.f, t.accent);
        break;
    case PanelTrim::none:
        break;
    }
}

// Fills a surface in the theme's material. `radius` is the component's own corner radius.
inline void paintSurface(juce::Graphics& g, juce::Rectangle<float> b, float radius, Level lvl, const Tokens& t) {
    const auto fill = levelFill(t, lvl);
    const float s = t.scale;
    switch (t.surface) {
    case Surface::flat:
        fillRound(g, b, radius, fill); break;
    case Surface::glass: {
        g.setGradientFill(juce::ColourGradient(fill.brighter(lvl == Level::well ? 0.f : 0.12f), b.getX(), b.getY(),
                                               fill, b.getX(), b.getBottom(), false));
        g.fillRoundedRectangle(b, radius);
        Texture::tile(g, "scanlines", b, radius, lvl == Level::well ? 0.02f : 0.035f);  // visible scanlines
        if (lvl != Level::window) {
            strokeRound(g, b, radius, t.edge.withAlpha(lvl == Level::raised ? 0.85f : 0.65f), 1.5f * s);  // glow line
            strokeRound(g, b.reduced(2.5f * s), juce::jmax(0.f, radius - 2.f), t.glow.withAlpha(0.14f), 1.f);
            if (lvl == Level::panel && b.getWidth() > 60.f * s) {  // clipped luminous corner brackets
                const float L = 10.f * s; g.setColour(t.glow);
                for (auto sx : { -1.f, 1.f }) for (auto sy : { -1.f, 1.f }) {
                    const float cx = sx < 0 ? b.getX() + 3.f : b.getRight() - 3.f, cy = sy < 0 ? b.getY() + 3.f : b.getBottom() - 3.f;
                    g.drawLine(cx, cy, cx - sx * L, cy, 2.f * s); g.drawLine(cx, cy, cx, cy - sy * L, 2.f * s);
                }
            }
        }
        break; }
    case Surface::neumorphic: {
        const float m = juce::jmin(4.f * s, juce::jmin(b.getWidth(), b.getHeight()) * 0.12f);
        auto face = b.reduced(m);
        const bool light = isLightTheme(t);
        const auto dark = juce::Colours::black.withAlpha(light ? 0.22f : 0.55f);
        const auto lite = juce::Colours::white.withAlpha(light ? 0.95f : 0.07f);
        juce::Path p; p.addRoundedRectangle(face, radius);
        if (lvl == Level::well) {  // pressed in: fill, then a dark top-left and light bottom-right inner rim
            fillRound(g, face, radius, fill);
            juce::Graphics::ScopedSaveState ss(g); g.reduceClipRegion(p);
            g.setColour(dark); g.strokePath(p, juce::PathStrokeType(2.5f * s), juce::AffineTransform::translation(1.6f * s, 1.6f * s));
            g.setColour(lite); g.strokePath(p, juce::PathStrokeType(2.5f * s), juce::AffineTransform::translation(-1.6f * s, -1.6f * s));
            g.setColour(fill); g.fillRoundedRectangle(face.reduced(2.5f * s), juce::jmax(0.f, radius - 2.f));
        } else {  // raised: soft dark shadow bottom-right, soft light shadow top-left
            const float blur = (lvl == Level::raised ? 5.f : 8.f) * s, off = (lvl == Level::raised ? 2.f : 3.f) * s;
            juce::DropShadow(dark, juce::roundToInt(blur), { juce::roundToInt(off), juce::roundToInt(off) }).drawForPath(g, p);
            juce::DropShadow(lite, juce::roundToInt(blur), { -juce::roundToInt(off), -juce::roundToInt(off) }).drawForPath(g, p);
            fillRound(g, face, radius, lvl == Level::window ? fill : fill.brighter(light ? 0.02f : 0.04f));
        }
        break; }
    case Surface::metal: {
        g.setGradientFill(juce::ColourGradient(fill.brighter(lvl == Level::well ? 0.f : 0.10f), b.getX(), b.getY(),
                                               fill.darker(0.06f), b.getX(), b.getBottom(), false));
        g.fillRoundedRectangle(b, radius);
        if (lvl != Level::well) Texture::tile(g, "brushed-metal", b, radius, isLightTheme(t) ? 0.35f : 0.22f);
        const bool light = isLightTheme(t);
        g.setColour(juce::Colours::white.withAlpha(light ? 0.55f : 0.10f));
        g.drawLine(b.getX() + radius, b.getY() + 1.f, b.getRight() - radius, b.getY() + 1.f, 1.f);       // top bevel
        g.setColour(juce::Colours::black.withAlpha(light ? 0.22f : 0.5f));
        g.drawLine(b.getX() + radius, b.getBottom() - 1.f, b.getRight() - radius, b.getBottom() - 1.f, 1.f);
        if (lvl == Level::panel && b.getWidth() > 90.f * s && b.getHeight() > 90.f * s) {  // engraved screws in the corners
            const float r = 3.f * s, in = 9.f * s;
            for (auto c : { juce::Point<float>(b.getX() + in, b.getY() + in), { b.getRight() - in, b.getY() + in },
                            { b.getX() + in, b.getBottom() - in }, { b.getRight() - in, b.getBottom() - in } })
                paintScrew(g, c, r, t);
        }
        break; }
    case Surface::pixel: {
        const float sh = juce::jmin(3.f * s, juce::jmin(b.getWidth(), b.getHeight()) * 0.15f);
        auto face = b.withTrimmedRight(sh).withTrimmedBottom(sh);
        if (lvl != Level::window) { g.setColour(juce::Colours::black.withAlpha(0.55f)); g.fillRect(face.translated(sh, sh)); }
        g.setColour(fill); g.fillRect(face);
        Texture::tile(g, "dot-grid", face, 0.f, lvl == Level::well ? 0.06f : 0.14f);
        if (lvl != Level::window) { g.setColour(lvl == Level::well ? t.edge.darker(0.4f) : t.edge); g.drawRect(face, 2.f * s); }
        break; }
    case Surface::drafting: {
        g.setColour(fill); g.fillRect(b);
        if (lvl != Level::well) {
            juce::Graphics::ScopedSaveState ss(g); g.reduceClipRegion(b.toNearestInt());
            const float step = 12.f * s;
            g.setColour(t.textMain.withAlpha(lvl == Level::window ? 0.07f : 0.11f));
            for (float x = b.getX(); x < b.getRight(); x += step) g.drawLine(x, b.getY(), x, b.getBottom(), 1.f);
            for (float y = b.getY(); y < b.getBottom(); y += step) g.drawLine(b.getX(), y, b.getRight(), y, 1.f);
        }
        if (lvl != Level::window) {
            g.setColour(t.edge.withAlpha(lvl == Level::well ? 0.6f : 0.9f)); g.drawRect(b, 1.f);
            if (lvl == Level::panel && b.getWidth() > 60.f * s) {  // registration ticks at the corners
                const float L = 7.f * s; g.setColour(t.textMain);
                for (auto c : { b.getTopLeft(), b.getTopRight(), b.getBottomLeft(), b.getBottomRight() }) {
                    g.drawLine(c.x - L, c.y, c.x + L, c.y, 1.f); g.drawLine(c.x, c.y - L, c.x, c.y + L, 1.f);
                }
            }
        }
        break; }
    case Surface::wood: {
        const float r = juce::jmin(radius, juce::jmin(b.getWidth(), b.getHeight()) * 0.5f);
        juce::Path p; p.addRoundedRectangle(b.getX(), b.getY(), b.getWidth(), b.getHeight(), r, r, true, false, false, true);  // asymmetric: TL + BR round
        g.setColour(fill); g.fillPath(p);
        if (lvl != Level::well) {
            juce::Graphics::ScopedSaveState ss(g); g.reduceClipRegion(b.toNearestInt());
            g.setColour(t.edge.withAlpha(lvl == Level::window ? 0.10f : 0.22f));
            for (float y = b.getY() + 6.f * s, k = 0.f; y < b.getBottom(); y += 9.f * s, k += 1.f) {  // bark contour lines
                juce::Path l; l.startNewSubPath(b.getX(), y);
                l.quadraticTo(b.getCentreX(), y + (std::fmod(k, 2.f) < 1.f ? 5.f : -5.f) * s, b.getRight(), y + 2.f * s);
                g.strokePath(l, juce::PathStrokeType(1.f));
            }
        }
        if (lvl != Level::window) { g.setColour(t.edge.withAlpha(0.7f)); g.strokePath(p, juce::PathStrokeType(1.5f * s)); }
        break; }
    case Surface::alloy: {
        const float r = juce::jmin(radius, 2.f * s);
        g.setGradientFill(juce::ColourGradient(fill.brighter(lvl == Level::well ? 0.f : 0.14f), b.getX(), b.getY(), fill.darker(0.08f), b.getX(), b.getBottom(), false));
        g.fillRoundedRectangle(b, r);
        if (lvl != Level::window) strokeRound(g, b, r, t.edge, 1.5f * s);
        if (lvl == Level::panel && b.getWidth() > 60.f * s) {  // vermilion equipment trim along the top
            g.setColour(t.accent); g.fillRect(b.getX() + 2.f, b.getY() + 2.f, b.getWidth() - 4.f, 3.f * s);
            g.setColour(juce::Colours::white.withAlpha(0.06f)); g.drawLine(b.getX() + 2.f, b.getY() + 6.f * s, b.getRight() - 2.f, b.getY() + 6.f * s, 1.f);
        }
        break; }
    case Surface::paper: {
        const float c = 7.f * s;
        auto p = chamferPath(b.reduced(1.f), c, true, false, true, false);  // cut corners
        if (lvl != Level::window && lvl != Level::well) {  // mounted: soft shadow under the sheet
            juce::DropShadow(juce::Colours::black.withAlpha(0.28f), juce::roundToInt(4.f * s), { juce::roundToInt(2.f * s), juce::roundToInt(2.f * s) }).drawForPath(g, p);
        }
        g.setColour(lvl == Level::well ? fill.darker(0.04f) : fill); g.fillPath(p);
        { juce::Graphics::ScopedSaveState ss(g); g.reduceClipRegion(p);
          scatterLines(g, b, juce::jmax(6, int(b.getWidth() * b.getHeight() / 900.f)), 7.f * s, t.textMain.withAlpha(0.07f), float(int(lvl))); }  // paper fibres
        if (lvl != Level::window) { g.setColour(t.edge.withAlpha(lvl == Level::well ? 0.55f : 0.8f)); g.strokePath(p, juce::PathStrokeType(1.f)); }
        break; }
    case Surface::powder: {
        auto p = chamferPath(b.reduced(1.f), 5.f * s, true, true, true, true);  // chamfered edges
        g.setColour(fill); g.fillPath(p);
        if (t.id == "signal-yellow" && lvl == Level::panel && b.getHeight() > 60.f * s) {
            juce::Graphics::ScopedSaveState ss(g); g.reduceClipRegion(p);
            const float h = 7.f * s; g.setColour(t.textMain.withAlpha(0.85f));
            for (float x = b.getX() - h; x < b.getRight(); x += h * 2.f) {
                const float y = b.getY() + 2.f * s;
                juce::Path q;
                q.startNewSubPath(x, y);
                q.lineTo(x + h, y);
                q.lineTo(x + h + h * .7f, y + h);
                q.lineTo(x + h * .7f, y + h);
                q.closeSubPath();
                g.fillPath(q);
            }
        }
        if (lvl != Level::window) { g.setColour(t.edge.withAlpha(lvl == Level::well ? 0.7f : 1.f)); g.strokePath(p, juce::PathStrokeType(1.5f * s)); }
        break; }
    }
}

// Decorative edge. Themes that draw their own edge (neumorphic: none; pixel: hard border) skip it.
// Meaningful edges (selected, muted, personal ring, focus) still use strokeRound so state stays visible.
inline void paintEdge(juce::Graphics& g, juce::Rectangle<float> b, float radius, juce::Colour c, float w, const Tokens& t) {
    if (t.surface == Surface::neumorphic || t.surface == Surface::pixel || t.surface == Surface::paper
        || t.surface == Surface::powder || t.surface == Surface::wood || t.surface == Surface::drafting) return;  // these draw their own outline
    strokeRound(g, b, radius, c, w);
}

// Fader cap in the theme's shape. `r` is the cap rectangle (capWidth x capHeight) centred on the value.
inline void paintCap(juce::Graphics& g, juce::Rectangle<float> r, const Tokens& t, bool hot, bool enabled) {
    const float s = t.scale;
    auto fill = !enabled ? t.textDisabled : (hot ? t.capFill.brighter(0.15f) : t.capFill);
    switch (t.capStyle) {
    case CapStyle::bar:
        if (std::abs(r.getWidth() - r.getHeight()) < 1.f) { g.setColour(fill); g.fillEllipse(r); }  // square box = slider knob
        else fillRound(g, r, 2.f, fill);
        break;
    case CapStyle::glowBar:
        if (enabled) for (int i = 3; i >= 1; --i) fillRound(g, r.expanded(float(i) * 1.6f * s), 3.f + float(i), t.glow.withAlpha(0.10f));
        fillRound(g, r, 2.f, fill); break;
    case CapStyle::puck: {  // round raised puck
        const float d = r.getWidth() * 0.62f;
        auto c = juce::Rectangle<float>(d, d).withCentre(r.getCentre());
        juce::Path p; p.addEllipse(c);
        const bool light = isLightTheme(t);
        juce::DropShadow(juce::Colours::black.withAlpha(light ? 0.28f : 0.6f), juce::roundToInt(5.f * s), { juce::roundToInt(2.f * s), juce::roundToInt(2.f * s) }).drawForPath(g, p);
        g.setColour(fill); g.fillEllipse(c);
        g.setColour(t.edge.withAlpha(0.6f)); g.drawLine(c.getCentreX() - d * 0.22f, c.getCentreY(), c.getCentreX() + d * 0.22f, c.getCentreY(), 1.5f * s);
        break; }
    case CapStyle::knurled: {  // metal cap with grip lines and a marker line
        auto cap = r.withSizeKeepingCentre(r.getWidth(), r.getHeight() * 1.7f);
        fillRound(g, cap, 2.f, fill);
        g.setColour(juce::Colours::black.withAlpha(0.28f));
        for (float x = cap.getX() + 3.f * s; x < cap.getRight() - 2.f; x += 3.f * s) g.drawLine(x, cap.getY() + 1.f, x, cap.getBottom() - 1.f, 1.f);
        g.setColour(t.capLine); g.drawLine(cap.getX() + 2.f, cap.getCentreY(), cap.getRight() - 2.f, cap.getCentreY(), 1.6f * s);
        g.setColour(t.edge); g.drawRect(cap, 1.f);
        break; }
    case CapStyle::crosshair: {  // drafting saddle with a crosshair
        auto c = r.withSizeKeepingCentre(r.getWidth(), r.getHeight() * 1.6f);
        g.setColour(fill); g.fillRect(c); g.setColour(t.edge); g.drawRect(c, 1.5f * s);
        g.setColour(t.textMain); g.drawLine(c.getCentreX(), c.getY() - 4.f * s, c.getCentreX(), c.getBottom() + 4.f * s, 1.f);
        g.drawLine(c.getX() - 4.f * s, c.getCentreY(), c.getRight() + 4.f * s, c.getCentreY(), 1.f);
        break; }
    case CapStyle::pebble: {  // oval pebble
        auto c = r.withSizeKeepingCentre(r.getWidth() * 0.9f, r.getHeight() * 2.6f);
        g.setColour(fill); g.fillEllipse(c); g.setColour(t.edge); g.drawEllipse(c, 1.5f * s);
        g.setColour(juce::Colours::white.withAlpha(0.35f)); g.fillEllipse(c.reduced(c.getWidth() * 0.3f, c.getHeight() * 0.34f).translated(-c.getWidth() * 0.08f, -c.getHeight() * 0.1f));
        break; }
    case CapStyle::paddle: {  // ribbed paddle
        auto c = r.withSizeKeepingCentre(r.getWidth() * 0.9f, r.getHeight() * 2.4f);
        fillRound(g, c, 2.f, fill); g.setColour(juce::Colours::black.withAlpha(0.3f));
        for (float y = c.getY() + 3.f * s; y < c.getBottom() - 2.f; y += 3.f * s) g.drawLine(c.getX() + 3.f, y, c.getRight() - 3.f, y, 1.f);
        g.setColour(t.accent); g.fillRect(c.getX() + 2.f, c.getCentreY() - 1.f, c.getWidth() - 4.f, 2.f * s);
        strokeRound(g, c, 2.f, t.edge, 1.5f * s);
        break; }
    case CapStyle::foldTab: {  // two-tone folded tab with a cut corner
        auto c = r.withSizeKeepingCentre(r.getWidth(), r.getHeight() * 2.1f);
        auto p = chamferPath(c, 6.f * s, false, true, false, true);
        g.setColour(fill); g.fillPath(p);
        { juce::Graphics::ScopedSaveState ss(g); g.reduceClipRegion(p); g.setColour(fill.darker(0.28f)); g.fillRect(c.withTrimmedTop(c.getHeight() * 0.5f)); }
        g.setColour(t.edge); g.strokePath(p, juce::PathStrokeType(1.5f * s));
        g.drawLine(c.getX(), c.getCentreY(), c.getRight(), c.getCentreY(), 1.f);
        break; }
    case CapStyle::guarded: {  // grip inside a guard frame
        auto c = r.withSizeKeepingCentre(r.getWidth() + 6.f * s, r.getHeight() * 2.2f);
        g.setColour(t.panel); g.fillRect(c); g.setColour(t.edge); g.drawRect(c, 2.f * s);
        auto grip = c.reduced(4.f * s, 3.f * s); g.setColour(fill); g.fillRect(grip);
        g.setColour(t.panel); for (float x = grip.getX() + 4.f * s; x < grip.getRight() - 2.f; x += 4.f * s) g.drawLine(x, grip.getY() + 2.f, x, grip.getBottom() - 2.f, 1.5f * s);
        break; }
    case CapStyle::block: {  // square hard block
        const float d = r.getHeight() * 2.2f;
        auto c = juce::Rectangle<float>(d, d).withCentre(r.getCentre());
        g.setColour(juce::Colours::black.withAlpha(0.55f)); g.fillRect(c.translated(2.f * s, 2.f * s));
        g.setColour(fill); g.fillRect(c);
        g.setColour(t.capLine); g.drawRect(c, 2.f * s);
        break; }
    }
}

// Cap size on a mixer strip at scale 1, for paintCap. Each shape draws taller than its box (pebble 2.6 times,
// puck 0.62 of the width), so each has its own box and the drawn cap ends inside 12 px above and below the value.
inline juce::Point<float> stripCapSize(const Tokens& t) {
    switch (t.capStyle) {
    case CapStyle::puck: return { 34.f, 20.f };
    case CapStyle::knurled: return { 42.f, 12.f };
    case CapStyle::block: return { 40.f, 9.f };
    case CapStyle::crosshair: return { 22.f, 10.f };
    case CapStyle::pebble: case CapStyle::paddle: return { 44.f, 8.f };
    case CapStyle::foldTab: return { 40.f, 10.f };
    case CapStyle::guarded: return { 44.f, 10.f };
    case CapStyle::bar: case CapStyle::glowBar: break;
    }
    return { 50.f, 12.f };
}

// ---- Readouts: numbers and short values ----------------------------------------------------------
inline void drawSevenSeg(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> area, juce::Colour on,
                         const Tokens& t, juce::Justification j) {
    static const char* seg[10] = { "abcdef", "bc", "abdeg", "abcdg", "bcfg", "acdfg", "acdefg", "abc", "abcdefg", "abcdfg" };
    const float h = juce::jmin(area.getHeight() * 0.82f, 24.f * t.scale), w = h * 0.52f, gap = w * 0.38f, th = juce::jmax(1.6f, w * 0.2f);
    float total = 0.f;
    for (auto ch : s) total += (ch >= '0' && ch <= '9' ? w : ch == '.' ? th : ch == ' ' ? w * 0.5f : w * 0.9f) + gap;
    total -= gap;
    float x = j.testFlags(juce::Justification::right) ? area.getRight() - total
            : j.testFlags(juce::Justification::horizontallyCentred) ? area.getCentreX() - total * 0.5f : area.getX();
    const float y = area.getCentreY() - h * 0.5f;
    for (auto ch : s) {
        if (ch >= '0' && ch <= '9') {
            const auto on_ = juce::String(seg[ch - '0']);
            auto bar = [&](char id, float bx, float by, float bw, float bh) {
                g.setColour(on_.containsChar(id) ? on : on.withAlpha(0.12f)); g.fillRoundedRectangle(bx, by, bw, bh, th * 0.4f);
            };
            const float hh = h * 0.5f;
            bar('a', x + th * 0.5f, y, w - th, th);            bar('d', x + th * 0.5f, y + h - th, w - th, th);
            bar('g', x + th * 0.5f, y + hh - th * 0.5f, w - th, th);
            bar('f', x, y + th * 0.5f, th, hh - th);           bar('b', x + w - th, y + th * 0.5f, th, hh - th);
            bar('e', x, y + hh + th * 0.0f, th, hh - th * 0.5f); bar('c', x + w - th, y + hh, th, hh - th * 0.5f);
            x += w + gap;
        } else if (ch == '.') { g.setColour(on); g.fillRect(x, y + h - th, th, th); x += th + gap; }
        else if (ch == ' ') x += w * 0.5f + gap;
        else {  // letters (for example "m", "s") fall back to the mono face at the same height
            g.setColour(on); g.setFont(t.mono(h * 0.8f / t.scale)); g.drawText(juce::String::charToString(ch), juce::Rectangle<float>(x, y, w * 0.9f, h), juce::Justification::centred, false);
            x += w * 0.9f + gap;
        }
    }
}
inline void drawReadout(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> b, const Tokens& t, juce::Colour c,
                        juce::Justification j = juce::Justification::centredRight, bool disabled = false) {
    switch (t.readoutStyle) {
    case ReadoutStyle::plain: drawText(g, s, b, t.ui(t.fontMono), c, j); break;
    case ReadoutStyle::mono:  // mono with a soft glow
        if (!disabled) drawText(g, s, b.translated(0.f, 0.f), t.mono(t.fontMono), t.glow.withAlpha(0.35f), j);
        drawText(g, s, b, t.mono(t.fontMono), c, j); break;
    case ReadoutStyle::sevenSegment:  // segments are drawn as shapes (the DSEG7 font is not in the asset library)
        drawSevenSeg(g, s, b, disabled ? c : (isLightTheme(t) ? t.red.darker(0.1f) : t.meterLow), t, j); break;
    case ReadoutStyle::pixel: drawText(g, s, b, t.pixel(t.fontMono), c, j); break;
    case ReadoutStyle::stencil: {  // mono text with a dashed stencil rule under it
        const auto f = t.mono(t.fontMono); const float w = f.getStringWidthFloat(s);
        drawText(g, s, b, f, c, j);
        const float x0 = j.testFlags(juce::Justification::right) ? b.getRight() - w : j.testFlags(juce::Justification::horizontallyCentred) ? b.getCentreX() - w * 0.5f : b.getX();
        g.setColour(c.withAlpha(0.7f)); const float y = b.getCentreY() + t.fontMono * t.scale * 0.62f;
        for (float x = x0; x < x0 + w; x += 5.f * t.scale) g.drawLine(x, y, juce::jmin(x + 3.f * t.scale, x0 + w), y, 1.f);
        break; }
    case ReadoutStyle::sapBadge: {  // small rounded badge
        const auto f = t.ui(t.fontMono); const float w = f.getStringWidthFloat(s) + 14.f * t.scale, h = juce::jmin(b.getHeight(), (t.fontMono + 7.f) * t.scale);
        auto box = juce::Rectangle<float>(w, h).withCentre(b.getCentre());
        if (j.testFlags(juce::Justification::right)) box = box.withRightX(b.getRight()); else if (j.testFlags(juce::Justification::left)) box = box.withX(b.getX());
        g.setColour(t.accent.withAlpha(disabled ? 0.08f : 0.22f)); g.fillRoundedRectangle(box, h * 0.5f);
        g.setColour(t.accent.withAlpha(0.8f)); g.drawRoundedRectangle(box.reduced(0.5f), h * 0.5f, 1.f);
        drawText(g, s, box, f, c, juce::Justification::centred); break; }
    case ReadoutStyle::splitCounter: case ReadoutStyle::industrial: {  // dark counter box with digits; broadcast adds a split line
        const auto f = t.mono(t.fontMono + 1.f); const float w = f.getStringWidthFloat(s) + 14.f * t.scale, h = juce::jmin(b.getHeight(), (t.fontMono + 8.f) * t.scale);
        auto box = juce::Rectangle<float>(w, h).withCentre(b.getCentre());
        if (j.testFlags(juce::Justification::right)) box = box.withRightX(b.getRight()); else if (j.testFlags(juce::Justification::left)) box = box.withX(b.getX());
        g.setColour(t.readoutFill); g.fillRect(box); g.setColour(t.edge); g.drawRect(box, 1.f);
        if (t.readoutStyle == ReadoutStyle::splitCounter) { g.setColour(t.accent.withAlpha(0.8f)); g.drawLine(box.getCentreX(), box.getY() + 2.f, box.getCentreX(), box.getBottom() - 2.f, 1.f); }
        else { g.setColour(t.accent); g.fillRect(box.getX(), box.getBottom() - 2.f * t.scale, box.getWidth(), 2.f * t.scale); }
        drawText(g, s, box, f, disabled ? c : t.readoutText, juce::Justification::centred); break; }
    case ReadoutStyle::ticket: {  // angled ticket
        const auto f = t.ui(t.fontMono); const float w = f.getStringWidthFloat(s) + 18.f * t.scale, h = juce::jmin(b.getHeight(), (t.fontMono + 7.f) * t.scale);
        auto box = juce::Rectangle<float>(w, h).withCentre(b.getCentre());
        if (j.testFlags(juce::Justification::right)) box = box.withRightX(b.getRight()); else if (j.testFlags(juce::Justification::left)) box = box.withX(b.getX());
        const float k = h * 0.35f; juce::Path p;
        p.startNewSubPath(box.getX() + k, box.getY()); p.lineTo(box.getRight(), box.getY()); p.lineTo(box.getRight() - k, box.getBottom()); p.lineTo(box.getX(), box.getBottom()); p.closeSubPath();
        g.setColour(t.raised); g.fillPath(p); g.setColour(t.edge); g.strokePath(p, juce::PathStrokeType(1.f));
        drawText(g, s, box, f, c, juce::Justification::centred); break; }
    }
}
// Header text: face and capitals follow the theme.
inline void drawHeader(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> b, const Tokens& t, float size,
                       juce::Colour c, juce::Justification j = juce::Justification::centredLeft) {
    drawText(g, t.caps(s), b, t.header(size), c, j);
}

// ---- Meters (all styles). level / peak are 0..1. ---------------------------------------------------------------------
inline juce::Colour levelColour(const Tokens& t, float pos) {  // pos 0..1 along the meter
    if (pos > 0.97f) return t.meterClip;
    return pos > 0.78f ? t.meterHigh : t.meterLow;
}
enum class Cell { rect, leaf, lamp, wedge };
inline void paintLedLane(juce::Graphics& g, juce::Rectangle<float> lane, bool vert, float level, float peak, const Tokens& t,
                         float pitch, float dot, int fixedCount = 0, bool square = false, Cell shape = Cell::rect) {
    const float length = vert ? lane.getHeight() : lane.getWidth();
    const int n = fixedCount > 0 ? fixedCount : juce::jmax(1, int(length / pitch));
    if (fixedCount > 0) { pitch = length / float(n); dot = pitch - 2.f * t.scale; }
    const int lit = int(std::round(level * float(n)));
    const int peakIdx = peak > 0.f ? juce::jlimit(0, n - 1, int(std::ceil(peak * float(n))) - 1) : -1;
    const float thick = vert ? lane.getWidth() : lane.getHeight();
    const float th = square ? thick - 1.f : juce::jmin(dot, thick - 1.f);
    for (int s = 0; s < n; ++s) {
        const float pos = (float(s) + 0.5f) / float(n), off = float(s) * pitch;
        auto cell = vert ? juce::Rectangle<float>(lane.getCentreX() - th * 0.5f, lane.getBottom() - off - dot, th, dot)
                         : juce::Rectangle<float>(lane.getX() + off, lane.getCentreY() - th * 0.5f, dot, th);
        const bool on = s < lit, isPeak = s == peakIdx && peakIdx >= lit, clip = peak >= 0.999f && s == n - 1;
        g.setColour(clip ? t.meterClip : (on || isPeak) ? levelColour(t, pos) : t.meterOff);
        switch (shape) {
        case Cell::rect: g.fillRect(cell); break;
        case Cell::lamp: g.fillEllipse(cell); break;
        case Cell::leaf: {  // leaf: two curves between opposite corners
            juce::Path p; p.startNewSubPath(cell.getX(), cell.getBottom());
            p.quadraticTo(cell.getX(), cell.getY(), cell.getRight(), cell.getY());
            p.quadraticTo(cell.getRight(), cell.getBottom(), cell.getX(), cell.getBottom()); p.closeSubPath(); g.fillPath(p); break; }
        case Cell::wedge: {  // diagonal cut
            juce::Path p; if (vert) { p.addTriangle(cell.getX(), cell.getBottom(), cell.getRight(), cell.getBottom(), cell.getRight(), cell.getY()); p.addTriangle(cell.getX(), cell.getBottom(), cell.getX(), cell.getY() + cell.getHeight() * 0.4f, cell.getRight(), cell.getY()); }
            else { p.addTriangle(cell.getX(), cell.getY(), cell.getX(), cell.getBottom(), cell.getRight(), cell.getBottom()); p.addTriangle(cell.getX(), cell.getY(), cell.getX() + cell.getWidth() * 0.6f, cell.getY(), cell.getRight(), cell.getBottom()); }
            g.fillPath(p); break; }
        }
    }
}
inline void paintVuWindow(juce::Graphics& g, juce::Rectangle<float> b, float level, const Tokens& t) {
    fillRound(g, b, 2.f, t.meterOff);
    g.setColour(t.edge.withAlpha(0.7f)); g.drawRect(b, 1.f);
    const float pivotX = b.getCentreX(), pivotY = b.getBottom() + b.getHeight() * 0.1f, len = b.getHeight() * 1.0f;
    for (int i = 0; i <= 8; ++i) {  // scale ticks, the last two are the red zone
        const float a = juce::jmap(float(i) / 8.f, -0.85f, 0.85f);
        const float x = pivotX + std::sin(a) * len * 1.0f, y = pivotY - std::cos(a) * len;
        g.setColour(i >= 7 ? t.meterClip : t.textDim);
        g.drawLine(x, y, x - std::sin(a) * 3.f, y + std::cos(a) * 3.f, 1.f);
    }
    const float a = juce::jmap(juce::jlimit(0.f, 1.f, level), -0.85f, 0.85f);
    juce::Graphics::ScopedSaveState clipS(g); g.reduceClipRegion(b.toNearestInt());
    g.setColour(t.meterHigh); g.drawLine(pivotX, pivotY, pivotX + std::sin(a) * len * 0.96f, pivotY - std::cos(a) * len * 0.96f, 1.6f * t.scale);
}
inline void paintMeterLane(juce::Graphics& g, juce::Rectangle<float> lane, bool vert, float level, float peak, const Tokens& t) {
    const float s = t.scale;
    switch (t.meterStyle) {
    case MeterStyle::segmented: paintLedLane(g, lane, vert, level, peak, t, 4.f * s, 2.f * s); break;
    case MeterStyle::vuNeedle:  paintLedLane(g, lane, vert, level, peak, t, 6.f * s, 4.f * s); break;  // LED ladder inside tracks
    case MeterStyle::blocks:    paintLedLane(g, lane, vert, level, peak, t, 0.f, 0.f, 8, true); break;
    case MeterStyle::leafPips:  paintLedLane(g, lane, vert, level, peak, t, 8.f * s, 6.f * s, 0, true, Cell::leaf); break;
    case MeterStyle::tallyLamps: { const float th = vert ? lane.getWidth() : lane.getHeight(); paintLedLane(g, lane, vert, level, peak, t, th + 3.f * s, th, 0, true, Cell::lamp); break; }
    case MeterStyle::wedges:    paintLedLane(g, lane, vert, level, peak, t, 7.f * s, 5.f * s, 0, true, Cell::wedge); break;
    case MeterStyle::runway:    paintLedLane(g, lane, vert, level, peak, t, 10.f * s, 6.f * s, 0, true, Cell::rect); break;
    case MeterStyle::trace: {  // a thin trace line with a ruler beside it
        const float cx = vert ? lane.getCentreX() : lane.getCentreY();
        const float a0 = vert ? lane.getBottom() : lane.getX(), len = vert ? -lane.getHeight() : lane.getWidth();
        auto pt = [&](float along, float off) { return vert ? juce::Point<float>(cx + off, a0 + along) : juce::Point<float>(a0 + along, cx + off); };
        g.setColour(t.meterOff.brighter(0.2f)); g.drawLine({ pt(0.f, 0.f), pt(len, 0.f) }, 1.5f * s);
        g.setColour(t.textDim.withAlpha(0.7f));
        int k = 0; for (float d = 0.f; std::abs(d) <= std::abs(len); d += (vert ? -8.f : 8.f) * s, ++k) g.drawLine({ pt(d, -(k % 4 == 0 ? 4.f : 2.f) * s), pt(d, 0.f) }, 1.f);
        if (level > 0.f) { g.setColour(levelColour(t, level)); g.drawLine({ pt(0.f, 0.f), pt(len * level, 0.f) }, 2.5f * s); }
        if (peak > 0.f) { g.setColour(peak >= 0.999f ? t.meterClip : t.textMain); g.drawLine({ pt(len * peak, -3.f * s), pt(len * peak, 3.f * s) }, 1.5f * s); }
        break; }
    case MeterStyle::solidGlow: case MeterStyle::smooth: {
        const bool glow = t.meterStyle == MeterStyle::solidGlow;
        const float th = juce::jmin(vert ? lane.getWidth() : lane.getHeight(), glow ? 4.f * s : 5.f * s);
        auto track = vert ? juce::Rectangle<float>(th, lane.getHeight()).withCentre(lane.getCentre()) : juce::Rectangle<float>(lane.getWidth(), th).withCentre(lane.getCentre());
        const float rad = glow ? 1.f : th * 0.5f;
        fillRound(g, track, rad, t.meterOff);
        auto fillR = vert ? track.withTop(track.getBottom() - track.getHeight() * level) : track.withWidth(track.getWidth() * level);
        const auto col = levelColour(t, level);
        if (level > 0.f) {
            if (glow) for (int i = 2; i >= 1; --i) fillRound(g, fillR.expanded(float(i), float(i)), 2.f, col.withAlpha(0.12f));
            fillRound(g, fillR, rad, col);
        }
        if (peak > 0.f) {
            g.setColour(peak >= 0.999f ? t.meterClip : t.textMain);
            if (vert) g.fillRect(track.getX() - 1.f, track.getBottom() - track.getHeight() * peak - 1.f, th + 2.f, 2.f);
            else g.fillRect(track.getX() + track.getWidth() * peak - 1.f, track.getY() - 1.f, 2.f, th + 2.f);
        }
        break; }
    }
}
// Whole meter: splits the bounds into mono/stereo lanes. Wide horizontal meters in the needle theme become VU windows.
inline void paintMeter(juce::Graphics& g, juce::Rectangle<float> b, bool vert, bool stereo, float l, float lp, float r, float rp, const Tokens& t) {
    const int lanes = stereo ? 2 : 1;
    if (!vert && t.meterStyle == MeterStyle::vuNeedle && b.getHeight() >= 12.f && b.getWidth() >= 60.f) {
        const float w = b.getWidth() / float(lanes);
        for (int i = 0; i < lanes; ++i) paintVuWindow(g, juce::Rectangle<float>(b.getX() + w * float(i), b.getY(), w - (i + 1 < lanes ? 3.f : 0.f), b.getHeight()), i == 0 ? l : r, t);
        return;
    }
    const float th = vert ? b.getWidth() / float(lanes) : b.getHeight() / float(lanes);
    for (int i = 0; i < lanes; ++i) {
        auto lane = vert ? juce::Rectangle<float>(b.getX() + th * float(i), b.getY(), th, b.getHeight())
                         : juce::Rectangle<float>(b.getX(), b.getY() + th * float(i), b.getWidth(), th);
        paintMeterLane(g, lane, vert, i == 0 ? l : r, i == 0 ? lp : rp, t);
    }
}

// Hover wash over any surface (instant in the pressed state, eased otherwise by `amount` 0..1).
inline void paintHover(juce::Graphics& g, juce::Rectangle<float> b, float radius, float amount, const Tokens& t, bool forceRound = false) {
    if (amount <= 0.f) return;
    g.setColour((isLightTheme(t) ? juce::Colours::black.withAlpha(0.07f) : juce::Colours::white.withAlpha(0.09f)).withMultipliedAlpha(amount));
    if (t.surface == Surface::pixel && !forceRound) g.fillRect(b); else g.fillRoundedRectangle(b, radius);
}
// Round rail / icon button body. Pixel theme draws a square; neumorphic a soft raised disc; others a flat disc.
inline void paintDisc(juce::Graphics& g, juce::Rectangle<float> b, juce::Colour fill, const Tokens& t,
                      bool forceRound = false) {
    if (t.surface == Surface::pixel && !forceRound) { g.setColour(juce::Colours::black.withAlpha(0.5f)); g.fillRect(b.translated(2.f, 2.f)); g.setColour(fill); g.fillRect(b); return; }
    if (t.surface == Surface::neumorphic) {
        juce::Path p; p.addEllipse(b.reduced(3.f));
        const bool light = isLightTheme(t);
        juce::DropShadow(juce::Colours::black.withAlpha(light ? 0.22f : 0.55f), 6, { 2, 2 }).drawForPath(g, p);
        juce::DropShadow(juce::Colours::white.withAlpha(light ? 0.95f : 0.07f), 6, { -2, -2 }).drawForPath(g, p);
        g.setColour(fill); g.fillEllipse(b.reduced(3.f)); return;
    }
    g.setColour(fill); g.fillEllipse(b);
}

// ---- Stateful mixin: tokens, hover (eased unless reducedMotion), focus, test hooks -----------
// B is juce::Component, juce::Button or juce::ComboBox.
template <class B>
class Stateful : public B {
public:
    template <class... A>
    explicit Stateful(A&&... a) : B(std::forward<A>(a)...), hoverMotion(*this), focusMotion(*this), pressMotion(*this) {
        B::setWantsKeyboardFocus(true);
    }
    Tokens tokens = Tokens::shell();
    virtual void setTokens(const Tokens& t) {
        tokens = t;
        if (t.reducedMotion) { hoverMotion.finish(); focusMotion.finish(); pressMotion.finish(); }
        B::repaint();
    }
    void forceHover(bool on) { forcedHover = on; B::repaint(); }
    void forceFocus(bool on) { forcedFocus = on; B::repaint(); }
    bool hot() const { return hover || forcedHover; }
    bool focused() const { return forcedFocus || B::hasKeyboardFocus(false); }
    float fade() const { return forcedHover ? 1.f : hoverMotion.get(); }
    float pressed() const { return pressMotion.get(); }   // 1 while held, back to 0 in pressMs
    void mouseEnter(const juce::MouseEvent& e) override {
        B::mouseEnter(e); hover = true; hoverMotion.set(1.f,tokens);
    }
    void mouseExit(const juce::MouseEvent& e) override {
        B::mouseExit(e); hover = false; hoverMotion.set(0.f,tokens);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        pressMotion.set(1.f,tokens,true);
        B::mouseDown(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        pressMotion.set(0.f,tokens,false,pressMs);
        B::mouseUp(e);
    }
    void focusGained(juce::Component::FocusChangeType t) override {
        B::focusGained(t); focusMotion.set(1.f,tokens); B::repaint();
    }
    void focusLost(juce::Component::FocusChangeType t) override {
        B::focusLost(t); focusMotion.set(0.f,tokens); B::repaint();
    }
    void paintOverChildren(juce::Graphics& g) override {
        B::paintOverChildren(g);
        if (!B::isEnabled()) return;
        const auto r = B::getLocalBounds().toFloat().reduced(2.f);
        // The crisp focus ring is immediate. This short inner glow settles behind it.
        const float f = forcedFocus ? 1.f : focusMotion.get();
        if (f > 0.f) strokeRound(g,r,tokens.radius,tokens.focus.withAlpha(.18f*f),3.f*tokens.scale);
        if (pressMotion.get() > 0.f) fillRound(g,r,tokens.radius,tokens.textMain.withAlpha(.06f*pressMotion.get()));
    }
private:
    bool hover = false, forcedHover = false, forcedFocus = false;
    MotionValue hoverMotion, focusMotion, pressMotion;
};

// ---- Accessible ranged value (faders and sliders) -----------------------------------------------
// Owner must have: double accValue() const; void setAccValue(double); double accMin(), accMax();
//                  juce::String accText() const.
template <class Owner>
class RangedHandler : public juce::AccessibilityHandler {
    struct Val : juce::AccessibilityValueInterface {  // base interface: lets the value text read "3m 0s"
        Owner& o;
        explicit Val(Owner& x) : o(x) {}
        bool isReadOnly() const override { return !o.isEnabled(); }
        double getCurrentValue() const override { return o.accValue(); }
        juce::String getCurrentValueAsString() const override { return o.accText(); }
        void setValue(double v) override { o.setAccValue(v); }
        void setValueAsString(const juce::String& s) override { o.setAccValue(s.getDoubleValue()); }
        AccessibleValueRange getRange() const override {
            return { { o.accMin(), o.accMax() }, (o.accMax() - o.accMin()) / 100.0 };
        }
    };
public:
    explicit RangedHandler(Owner& o)
        : AccessibilityHandler(o, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
                               Interfaces{ std::make_unique<Val>(o) }) {}
    juce::String getTitle() const override { return getComponent().getTitle(); }
};

}  // namespace ez::ui
