// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "DropDown.h"
#include "Meter.h"
#include "PillButton.h"
#include "SendButton.h"
#include "../EZEdition.h"

namespace ez::ui {

// Shared mixer painters and controls: used by the channel strip, listening strip, device row, profile row and mixer page.
inline juce::Colour mixerAccent(const Tokens& t) {
    return ezs041Accent(t);
}
inline juce::Colour mixerControlFill(const Tokens& t, juce::Colour accent, bool enabled,
                                    float hover, bool down, bool selected) {
    const auto base = selected ? t.raised.interpolatedWith(accent, .24f) : t.raised;
    return ezs041ControlFill(t,base,accent,enabled,hover,down);
}
inline void paintMixerOutline(juce::Graphics& g, juce::Rectangle<float> b, const Tokens& t,
                              juce::Colour accent, bool selected, bool focused, bool glow = true) {
    const float s = t.scale;
    const auto radius = juce::jmin(t.radius * s, juce::jmin(b.getWidth(), b.getHeight()) * .5f);
    if (glow) {
        if (!selected) strokeRound(g,b,radius,t.edge,s);
        paintEzs041Selection(g,b,t,accent,selected,focused);
        return;
    }
    strokeRound(g, b, radius, selected ? accent : t.edge, (selected ? 2.f : 1.f) * s);
    if (selected && glow && t.id == "cyberpunk") {
        constexpr float alpha[]{.30f,.16f,.08f};
        for (int i = 0; i < 3; ++i) {
            const auto inset = 2.f * s * float(i+1);
            if (b.getWidth() > 2.f*inset && b.getHeight() > 2.f*inset)
                strokeRound(g, b.reduced(inset), juce::jmax(0.f,radius-inset), accent.withAlpha(alpha[i]), s);
        }
    }
    if (focused) strokeRound(g, b.reduced(selected ? 2.f*s : 0.f), radius, t.focus, 2.f*s);
}

inline void drawMixerGlyph(juce::Graphics& g,const juce::String& id,juce::Rectangle<float> b,juce::Colour ink) {
    // These line glyphs extend the baseline embedded mixer icon set.
    const char* markup=nullptr;
    if (id=="layers") markup="M3 7l9-5 9 5-9 5z M3 12l9 5 9-5 M3 17l9 5 9-5";
    else if (id=="check") markup="M4 12l5 5L20 6";
    else if (id=="minus") markup="M5 12h14";
    else if (id=="pencil") markup="M4 16L16 4l4 4L8 20H4z M14 6l4 4";
    else if (id=="volume-2") markup="M3 9h4l5-4v14l-5-4H3z M16 9q3 3 0 6 M19 6q6 6 0 12";
    else if (id=="message-circle") markup="M4 19l1-4a8 8 0 1 1 4 4z";
    else if (id=="plug") markup="M8 3v5m8-5v5M6 8h12v4a6 6 0 0 1-12 0z M12 18v3";
    else if (id=="log-in") markup="M13 4h7v16h-7 M3 12h11m-4-4 4 4-4 4";
    else if (id=="list") markup="M8 5h13M8 12h13M8 19h13M3 5h1M3 12h1M3 19h1";
    else if (id=="table") markup="M3 4h18v16H3z M3 9h18M3 14h18M11 9v11";
    else if (id=="more-horizontal") markup="M5 12h.5M12 12h.5M19 12h.5";
    if (!markup) { Icon::draw(g,id,b,ink); return; }
    const float size=juce::jmin(b.getWidth(),b.getHeight());
    if (size<=0) return;
    const auto box=b.withSizeKeepingCentre(size,size);
    const auto path=juce::Drawable::parseSVGPath(markup);
    g.setColour(ink);
    g.strokePath(path,juce::PathStrokeType(2.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded),
                 juce::AffineTransform::scale(size/24.f).translated(box.getX(),box.getY()));
}

class MixerDropDown : public DropDown {
public:
    using DropDown::DropDown;
    void setMixerStyle(bool use) { modern=use; repaint(); }
    void paint(juce::Graphics& g) override {
        if (!modern) { DropDown::paint(g); return; }
        const auto b=getLocalBounds().toFloat();
        const auto accent=mixerAccent(tokens);
        const auto well = ezs041ControlFill(tokens,tokens.well,accent,isEnabled(),fade(),isMouseButtonDown());
        const auto ink=isEnabled()?(contrastRatio(tokens.textMain,well)>=4.5?tokens.textMain:textOn(well,tokens)):tokens.textDisabled;
        fillRound(g,b,juce::jmin(tokens.radius*tokens.scale,b.getHeight()*.5f),well);
        paintMixerOutline(g,b,tokens,accent,false,focused());
        const auto arrow=b.withTrimmedLeft(b.getWidth()-22.f*tokens.scale);
        const auto size=14.f*tokens.scale;
        drawMixerGlyph(g,"chevron-down",arrow.withSizeKeepingCentre(size,size),ink);
        drawText(g,getText().isEmpty()?getTextWhenNothingSelected():getText(),
                 b.withTrimmedLeft(8.f*tokens.scale).withTrimmedRight(arrow.getWidth()),tokens.ui(14),ink);
    }
private:
    bool modern=false;
};

class MixerPill : public PillButton {
public:
    MixerPill(const juce::String& text, const juce::String& title = {}, const juce::String& icon = {})
        : PillButton(text,title,icon), label(text), glyph(icon) {}
    void setMixerLabel(const juce::String& text) { if (label!=text) { label=text; setLabel(text); } }
    void setTrailingGlyph(const juce::String& icon) { trailing=icon; repaint(); }
    void setTabStyle(bool use) { tabStyle=use; glow=use; }
    void setMixerStyle(bool use, float size, const juce::String& icon = {},
                       float iconSize = 16.f, bool mono = false, int inset = 0) {
        modern = use; fontSize = size; glyph = icon; glyphSize = iconSize; monoFont = mono;
        iconInset = inset;
        repaint();
    }
    void paintButton(juce::Graphics& g, bool over, bool down) override {
        if (!modern) { PillButton::paintButton(g,over,down); return; }
        const auto b = getLocalBounds().toFloat();
        const auto mode = getMode();
        const auto colour = mode == Mode::muted ? tokens.red : mode == Mode::linked ? tokens.teal :
            accent.isTransparent() ? mixerAccent(tokens) : accent;
        const bool selected = isEnabled() && mode != Mode::idle;
        const auto fill = mixerControlFill(tokens, colour, isEnabled(), fade(), down, selected);
        if (tabStyle) {
            g.setColour(fill); g.fillRect(b);
            g.setColour(tokens.edge); g.drawRect(b,tokens.scale);
            if (selected) {
                if (tokens.id=="cyberpunk") paintMixerOutline(g,b,tokens,colour,true,false);
                g.setColour(colour); g.fillRect(b.withHeight(2.f*tokens.scale));
            }
            if (focused()) paintMixerOutline(g,b,tokens,colour,false,true,false);
        } else {
            fillRound(g,b,juce::jmin(tokens.radius*tokens.scale,b.getHeight()*.5f),fill);
            paintMixerOutline(g,b,tokens,colour,selected,focused(),glow);
        }
        const auto ink = isEnabled() ? textOn(fill,tokens) : tokens.textDisabled;
        auto textArea = b;
        if (glyph.isNotEmpty()) {
            const float s = glyphSize*tokens.scale;
            const auto font = tokens.ui(fontSize);
            const float gap = 6.f*tokens.scale;
            const float textWidth = font.getStringWidthFloat(label);
            const auto x = label.isEmpty() ? b.getCentreX()-s*.5f : iconInset > 0
                ? b.getX()+float(iconInset)*tokens.scale : b.getCentreX()-(textWidth+gap+s)*.5f;
            drawMixerGlyph(g,glyph,{x,b.getCentreY()-s*.5f,s,s},ink);
            textArea = textArea.withLeft(x+s+(iconInset > 0 ? (tabStyle?16.f:12.f)*tokens.scale : gap));
        }
        if (trailing.isNotEmpty()) {
            const auto right=b.getRight()-10.f*tokens.scale;
            const auto size=20.f*tokens.scale;
            const auto icon=juce::Rectangle<float>(right-size,b.getCentreY()-size*.5f,size,size);
            drawMixerGlyph(g,trailing,icon,ink);
            textArea=textArea.withRight(icon.getX()-4.f*tokens.scale);
        }
        if (label.isNotEmpty())
            drawText(g,label,textArea,tabStyle?tokens.header(fontSize):monoFont?tokens.mono(fontSize):tokens.ui(fontSize),ink,
                     glyph.isEmpty() ? juce::Justification::centred : juce::Justification::centredLeft);
    }
    juce::Colour accent;
    bool glow = false;
private:
    juce::String label,glyph,trailing;
    bool modern=false,monoFont=false,tabStyle=false;
    float fontSize = 14.f, glyphSize = 16.f;
    int iconInset = 0;
};

class MixerSend : public SendButton {
public:
    MixerSend(Kind kind, const juce::String& name) : SendButton(kind,name), personal(kind == Kind::personal) {}
    juce::Font captionFont() const { return tokens.ui(14).withHeight(juce::jmax(13.f,14.f*tokens.scale)); }
    void paintButton(juce::Graphics& g, bool over, bool down) override {
        if (!modern) { SendButton::paintButton(g,over,down); return; }
        const auto b = getLocalBounds().toFloat();
        const auto colour = isMuted() ? tokens.red : !accent.isTransparent() ? accent : personal ? tokens.teal : tokens.audience;
        const bool muted = isEnabled() && isMuted();
        const auto fill = mixerControlFill(tokens,colour,isEnabled(),fade(),down,muted);
        fillRound(g,b,juce::jmin(tokens.radius*tokens.scale,b.getHeight()*.5f),fill);
        paintMixerOutline(g,b,tokens,colour,muted,focused(),false);
        const auto ink = !isEnabled() ? tokens.textDisabled : contrastRatio(colour,fill) >= 3.0 ? colour : textOn(fill,tokens);
        const auto size = 18.f*tokens.scale;
        const bool wide = !accent.isTransparent();   // a public strip: icon left, word in the middle
        const auto icon = wide ? b.withSizeKeepingCentre(size,size).withX(12.f*tokens.scale)
                               : b.withSizeKeepingCentre(size,size).withY(0.f);
        Icon::draw(g,personal ? "headphones" : "radio",icon,ink);
        if (muted) {
            g.setColour(ink);
            g.drawLine(icon.getX(),icon.getY(),icon.getRight(),icon.getBottom(),2.f*tokens.scale);
        }
        drawText(g,caption(),wide ? b : b.withTrimmedTop(size),captionFont(),
                 isEnabled() ? textOn(fill,tokens) : tokens.textDisabled,juce::Justification::centred);
    }
    bool modern = false;
    juce::Colour accent;   // the channel colour of a public strip
    // The word drawn under the icon. The first-start guide quotes it.
    juce::String caption() const { return isEnabled() && isMuted() ? "Muted" : "Mute"; }
private:
    bool personal;
};

}  // namespace ez::ui
