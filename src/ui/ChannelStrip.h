// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "DropDown.h"
#include "Fader.h"
#include "PillButton.h"
#include "SendButton.h"
#include "SourceList.h"
#include "MixerControls.h"
#include "StripHeader.h"
#include "../EZEdition.h"

namespace ez::ui {

inline constexpr MixerRect ezs041ChannelRects[] {
    {"channel.surface",0,0,140,370}, {"channel.header",0,0,140,48},
    {"channel.personal",10,54,55,32}, {"channel.audience",75,54,55,32},
    {"channel.fader.0",8,88,57,153}, {"channel.fader.1",75,88,57,153},
    {"channel.readout.0",8,244,57,21}, {"channel.readout.1",75,244,57,21},
    {"channel.link",23,274,94,24}, {"channel.knobAction",10,305,120,24},
    {"channel.flatAction",10,336,120,24}
};
// Full channel strip: header, Personal + Audience faders, two send buttons, link, source list, two drop-downs.
class ChannelStrip : public juce::Component {
public:
    ChannelStrip(const juce::String& name, int barIndex)
        : header(name, barIndex), personal("Personal level"), audience("Audience level"),
          sendP(SendButton::Kind::personal, name), sendA(SendButton::Kind::audience, name),
          link("", "Link Personal and Audience faders", "link"), sources(name + " sources"),
          knob(name + " knob action"), muteAud(name + " audience mute action") {
        setTitle(name + " channel");
        for (juce::Component* c : std::initializer_list<juce::Component*>{ &header, &personal, &sendP, &sources })
            addAndMakeVisible(c);
        personal.setPersonal(true);
        personal.onReadoutChange = [this] { if (modern) repaint(); };
        audience.onReadoutChange = [this] { if (modern) repaint(rect(7)); };
        personal.setTitle(name + " level");
        setActions("Knob: Mute to All", "Mute to Audience");
        link.setClickingTogglesState(true);
        link.onClick = [this] { link.setMode(link.getToggleState() ? PillButton::Mode::linked : PillButton::Mode::idle); };
    }
    void setChannel(Channel c) {
        channel = c;
        header.setChannel(c);
        applyChannel();
    }
    // What the pill says.
    StripState state() { return personal.getMeter().stripState(); }
    void setEzs041Layout(bool use = true) {
        modern = use;
        sources.setVisible(!use);
        header.setMixerHeader(use);
        sendP.modern = sendA.modern = use;
        knob.setMixerStyle(use); muteAud.setMixerStyle(use);
        link.setMixerStyle(use,14,"link");
        setLinked(link.getToggleState());
        personal.setMixerLayout(use);
        audience.setMixerLayout(use);
        personal.getMeter().onStateChange = [this] {
            setDescription(stripStateText(state()));
            personal.repaint(); repaint();
        };
        applyChannel();
        resized(); repaint();
    }
    bool usesEzs041Layout() const { return modern; }
    void setLinked(bool value) {
        link.setMode(value ? PillButton::Mode::linked : PillButton::Mode::idle);
        if (modern) link.setMixerLabel(value ? "Linked" : "Link");
        link.setDescription(value ? "Linked" : "Unlinked");
    }
    void setTokens(const Tokens& t) {
        tokens = t;
        for (auto* c : std::initializer_list<Stateful<juce::Component>*>{ &header, &personal, &audience, &sources }) c->setTokens(t);
        sendP.setTokens(t); sendA.setTokens(t); link.setTokens(t); knob.setTokens(t); muteAud.setTokens(t);
        face = {};
        applyChannel();
        resized(); repaint();
    }
    void setSources(const juce::StringArray& s) { sources.setItems(s); }
    void setActions(const juce::String& knobText, const juce::String& audienceText) {
        knob.setDisplayText(knobText); muteAud.setDisplayText(audienceText);
    }
    StripHeader& getHeader() { return header; }
    Fader& getPersonalFader() { return personal; }
    Fader& getAudienceFader() { return audience; }
    SendButton& getPersonalSend() { return sendP; }
    SendButton& getAudienceSend() { return sendA; }
    PillButton& getLink() { return link; }
    SourceList& getSources() { return sources; }
    DropDown& getKnobDrop() { return knob; }
    DropDown& getButtonDrop() { return muteAud; }

    void paint(juce::Graphics& g) override {
        if (modern) {
            paintFace(g);
            paintStatePill(g, statePillBounds().toFloat(), tokens, tokens.channel(channel), state());
            paintReadouts(g);
            return;
        }
        auto b = getLocalBounds().toFloat().reduced(0.5f);
        paintSurface(g, b, tokens.radiusLarge, Level::panel, tokens);
        paintEdge(g, b, tokens.radiusLarge, tokens.teal.withAlpha(0.28f), 1.5f, tokens);
        // The analog meter uses the same meter well. Theme changes never move the controls.
        paintReadouts(g);
    }
    void resized() override {
        if (modern) {
            juce::Component* controls[]{&header,&sendP,&sendA,&personal,&audience,&link,&knob,&muteAud};
            constexpr int indices[]{1,2,3,4,5,8,9,10};
            for (size_t i = 0; i < std::size(controls); ++i) {
                controls[i]->setBounds(rect(indices[i]));
                if (controls[i]->getComponentID().isEmpty())
                    controls[i]->setComponentID(ezs041ChannelRects[indices[i]].id);
                controls[i]->setExplicitFocusOrder(int(i)+1);
            }
            const int w = baseWidth(), h = juce::roundToInt(getHeight() / tokens.scale);
            header.setBounds(at(0, 0, w, 48));
            personal.setBounds(at(8, 78, w - 16, h - 257).withTop(statePillBounds().getBottom()+2));
            sendP.setBounds(at(10, h - 60, w - 20, 46));
            personal.resized(); audience.resized();
            return;
        }
        const int w = getWidth(), m = tokens.px(8.f);
        header.setBounds(0, tokens.px(4.f), w, tokens.px(58.f));
        const int fy = tokens.px(69.f) + readoutHeight(), fw = tokens.px(float(tokens.faderWidth)), fh = tokens.px(float(tokens.faderHeight));
        const int gap = tokens.px(18.f), fx = (w - fw * 2 - gap) / 2;
        personal.setBounds(fx, fy, fw, fh); audience.setBounds(fx + fw + gap, fy, fw, fh);
        const int sb = tokens.px(float(tokens.sendButton));
        sendP.setBounds(personal.getX() + (fw - sb) / 2, personal.getBottom() - sb - tokens.px(4.f), sb, sb);
        sendA.setBounds(audience.getX() + (fw - sb) / 2, audience.getBottom() - sb - tokens.px(4.f), sb, sb);
        link.setBounds((w - tokens.px(28.f)) / 2, fy + fh + tokens.px(8.f), tokens.px(28.f), tokens.px(18.f));
        const int sy = link.getBottom() + tokens.px(5.f);
        sources.setBounds(m, sy, w - 2 * m, tokens.px(82.f));
        const int ry = sources.getBottom() + tokens.px(10.f), rh = tokens.px(float(tokens.rowHeight));
        knob.setBounds(m, ry, w - 2 * m, rh);
        muteAud.setBounds(m, ry + rh + tokens.px(8.f), w - 2 * m, rh);
        personal.setBounds((w - fw) / 2, fy, fw, fh);
        sendP.setBounds((w - sb) / 2, personal.getBottom() - sb - tokens.px(4.f), sb, sb);
        for (auto* f : { &personal, &audience }) f->resized();
    }
    Tokens tokens = Tokens::shell();
private:
    bool modern = false;
    Channel channel = Channel::system;
    juce::Image face;
    bool faceDim = false;
    int baseWidth() const { return juce::roundToInt(getWidth() / tokens.scale); }
    juce::Rectangle<int> at(int x, int y, int w, int h) const { return MixerRect{"", x, y, w, h}.scaled(tokens.scale); }
    juce::Rectangle<int> statePillBounds() const {
        auto pill = at(8, 52, baseWidth() - 16, 22);
        return pill.withHeight(juce::jmax(18, pill.getHeight()));
    }
    void applyChannel() {
        personal.setStripBank(modern, channel);
        sendP.accent = modern ? tokens.channel(channel).line : juce::Colour();
        face = {};
        repaint();
    }
    // The strip surface is still art: one cached image for each size, screen scale, theme and dim state.
    // A strip with no app is drawn in the neutral surface colours.
    void paintFace(juce::Graphics& g) {
        const bool dim = state() == StripState::noApp;
        const float density = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int w = juce::roundToInt(getWidth() * density), h = juce::roundToInt(getHeight() * density);
        if (w <= 0 || h <= 0) return;
        if (!face.isValid() || face.getWidth() != w || face.getHeight() != h || faceDim != dim) {
            face = juce::Image(juce::Image::ARGB, w, h, true);
            faceDim = dim;
            juce::Graphics art(face);
            art.addTransform(juce::AffineTransform::scale(density));
            const ChannelColours neutral{tokens.edge, tokens.textMain, tokens.panel, tokens.raised, tokens.well};
            paintStripSurface(art, getLocalBounds().toFloat(), tokens, dim ? neutral : tokens.channel(channel));
        }
        g.drawImageTransformed(face, juce::AffineTransform::scale(1.f / density));
    }
    juce::Rectangle<int> rect(int index) const { return ezs041ChannelRects[index].scaled(tokens.scale); }
    // P and A level numbers above the faders (reference layout). Read from the faders, so there is no second copy of the level.
    int readoutHeight() const { return tokens.px(26.f); }
    void paintReadouts(juce::Graphics& g) {
        if (modern) {
            int index = 6;
            for (const auto* f : {&personal}) {
                const auto area = at(8, juce::roundToInt(getHeight() / tokens.scale) - 175, baseWidth() - 16, 22).toFloat();
                const bool quiet = state() == StripState::muted || state() == StripState::noApp;
                const auto accent = quiet ? tokens.textMain : tokens.channel(channel).text;
                const auto surface = tokens.channel(channel).face;
                auto t = tokens;
                t.fontMono = 16.f;
                const auto bg = t.readoutStyle == ReadoutStyle::splitCounter || t.readoutStyle == ReadoutStyle::industrial
                    ? t.readoutFill : surface;
                drawReadout(g,juce::String(juce::roundToInt(f->getValue()*100.f))+"%",area,t,
                            contrastRatio(accent,bg)>=4.5 ? accent : textOn(bg,t),juce::Justification::centred);
                ++index;
            }
            return;
        }
        const int y = tokens.px(66.f), h = readoutHeight() - tokens.px(2.f);
        const auto one = [&](const Fader& f, const char* tag, juce::Colour c) {
            const auto b = juce::Rectangle<float>(float(f.getX()) - 6.f * tokens.scale, float(y), float(f.getWidth()) + 12.f * tokens.scale, float(h));
            auto tagBox = b.withWidth(float(tokens.px(14.f)));
            drawText(g, tag, tagBox, tokens.bold(tokens.fontSmall), c, juce::Justification::centred);
            drawReadout(g, juce::String(juce::roundToInt(f.getValue() * 100.f)), b.withTrimmedLeft(float(tokens.px(14.f))), tokens, c, juce::Justification::centred);
        };
        one(personal, "", tokens.teal);
    }
    StripHeader header; Fader personal, audience; MixerSend sendP, sendA; MixerPill link; SourceList sources;
    MixerDropDown knob, muteAud;
};

}  // namespace ez::ui
