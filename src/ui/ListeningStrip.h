// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"
#include "Fader.h"
#include "PillButton.h"
#include "SourceList.h"
#include "MixerControls.h"
#include "StripHeader.h"
#include <optional>
#include "../EZEdition.h"

namespace ez::ui {

inline constexpr MixerRect ezs041ListeningRects[] {
    {"listening.surface",0,0,171,370}, {"listening.header",0,0,171,49},
    {"listening.headphones",15,15,22,22}, {"listening.title",47,6,87,40},
    {"listening.menu",138,8,27,34}, {"listening.rule",7,48,157,1},
    {"listening.slot.0",22,56,55,27}, {"listening.slot.1",93,56,55,27},
    {"listening.fader.0",21,91,57,183}, {"listening.fader.1",91,91,57,183},
    {"listening.readout.0",21,280,57,22}, {"listening.readout.1",91,280,57,22},
    {"listening.mute",20,311,136,42}
};
// Listening Device strip: faders A and B, "A"/"B" selector buttons, device list box, Mute button.
class ListeningStrip : public juce::Component {
public:
    enum class Active { a, b };
    explicit ListeningStrip(const juce::String& name = "Listening Device")
        : header(name, 0), faderA("Listening device A level"), faderB("Listening device B level"),
          btnA("A", "Listening device A"), btnB("B", "Listening device B"), sources(name + " devices"),
          mute("Mute", "Mute listening device") {
        setTitle(name + " strip");
        faderA.onReadoutChange = [this]{ if (modern) repaint(rect(10)); };
        faderB.onReadoutChange = [this]{ if (modern) repaint(rect(11)); };
        sources.setItemColour(tokens.green);
        btnA.setRadius(8.f); btnB.setRadius(8.f); btnA.setFontSize(18.f); btnB.setFontSize(18.f);
        mute.setClickingTogglesState(true);
        mute.onClick = [this] { setMuted(mute.getToggleState()); };
        setActive(Active::a);
    }
    void setEzs041Layout(bool use = true) {
        modern = use;
        sources.setVisible(!use);
        header.setMixerHeader(use,true,{ezs041ListeningRects[2],ezs041ListeningRects[3],
                                       ezs041ListeningRects[4],ezs041ListeningRects[5]});
        for (auto* b : {&btnA,&btnB}) b->setMixerStyle(use,16,{},16,true);
        mute.setMixerStyle(use,16,"volume-2",20);
        setMuted(mute.getToggleState());
        faderA.setMixerLayout(use,true); faderB.setMixerLayout(use,true);
        resized(); repaint();
    }
    bool usesEzs041Layout() const { return modern; }
    void setTokens(const Tokens& t) {
        tokens = t;
        header.setTokens(t); faderA.setTokens(t); faderB.setTokens(t); sources.setTokens(t);
        btnA.setTokens(t); btnB.setTokens(t); mute.setTokens(t);
        btnA.accent = btnB.accent = tokens.teal;
        sources.setItemColour(t.green); resized(); repaint();
    }
    void setActive(Active a) {
        setSelection(a);
    }
    void setSelection(std::optional<Active> a) {
        if (a) active = *a;
        btnA.setMode(a == Active::a ? PillButton::Mode::active : PillButton::Mode::idle);
        btnB.setMode(a == Active::b ? PillButton::Mode::active : PillButton::Mode::idle);
        repaint();
    }
    Active getActive() const { return active; }
    void setMuted(bool m) {
        mute.setMode(m ? PillButton::Mode::muted : PillButton::Mode::idle);
        if (modern) mute.setMixerLabel(m ? "Unmute" : "Mute");
        mute.setToggleState(m, juce::dontSendNotification); mute.repaint();
    }
    void setDevices(const juce::StringArray& d) { sources.setItems(d); }
    Fader& getFaderA() { return faderA; }
    Fader& getFaderB() { return faderB; }
    StripHeader& getHeader() { return header; }
    PillButton& getButtonA() { return btnA; }
    PillButton& getButtonB() { return btnB; }
    PillButton& getMute() { return mute; }
    SourceList& getSources() { return sources; }

    void paint(juce::Graphics& g) override {
        if (header.getParentComponent() == nullptr) return;   // Public has no listening pair
        auto b = getLocalBounds().toFloat().reduced(0.5f);
        paintSurface(g, b, tokens.radiusLarge, Level::panel, tokens);
        if (modern) {
            paintEdge(g,b,tokens.radiusLarge,tokens.edge,1.f,tokens);
            auto t = tokens;
            t.fontMono = 16.f;
            const auto bg = t.readoutStyle == ReadoutStyle::splitCounter || t.readoutStyle == ReadoutStyle::industrial
                ? t.readoutFill : t.panel;
            const auto ink = contrastRatio(t.teal,bg)>=4.5 ? t.teal : textOn(bg,t);
            int i = 10;
            for (const auto* fader : {&faderA,&faderB})
                drawReadout(g,juce::String(juce::roundToInt(fader->getValue()*100.f))+"%",rect(i++).toFloat(),
                            t,ink,juce::Justification::centred);
            return;
        }
        paintEdge(g, b, tokens.radiusLarge, tokens.green.withAlpha(0.30f), 1.5f, tokens);
        const int y = tokens.px(66.f), h = tokens.px(24.f);
        const auto one = [&](const Fader& f, const char* tag) {
            const auto r = juce::Rectangle<float>(float(f.getX()) - 6.f * tokens.scale, float(y), float(f.getWidth()) + 12.f * tokens.scale, float(h));
            drawText(g, tag, r.withWidth(float(tokens.px(14.f))), tokens.bold(tokens.fontSmall), tokens.green, juce::Justification::centred);
            drawReadout(g, juce::String(juce::roundToInt(f.getValue() * 100.f)), r.withTrimmedLeft(float(tokens.px(14.f))), tokens, tokens.green, juce::Justification::centred);
        };
        one(faderA, "A"); one(faderB, "B");
    }
    void resized() override {
        if (modern) {
            juce::Component* controls[]{&header,&btnA,&btnB,&faderA,&faderB,&mute};
            constexpr int indices[]{1,6,7,8,9,12};
            for (size_t i=0;i<std::size(controls);++i) {
                controls[i]->setBounds(rect(indices[i]));
                controls[i]->setComponentID(ezs041ListeningRects[indices[i]].id);
                controls[i]->setExplicitFocusOrder(int(i)+1);
            }
            faderA.resized(); faderB.resized();
            return;
        }
        const int w = getWidth(), m = tokens.px(8.f);
        header.setBounds(0, tokens.px(4.f), w, tokens.px(58.f));
        const int fy = tokens.px(95.f), fw = tokens.px(float(tokens.faderWidth)), fh = tokens.px(float(tokens.faderHeight));
        const int gap = tokens.px(18.f), fx = (w - fw * 2 - gap) / 2, bs = tokens.px(40.f);
        faderA.setBounds(fx, fy, fw, fh); faderB.setBounds(fx + fw + gap, fy, fw, fh);
        btnA.setBounds(faderA.getX() + (fw - bs) / 2, faderA.getBottom() - bs - tokens.px(4.f), bs, bs);
        btnB.setBounds(faderB.getX() + (fw - bs) / 2, faderB.getBottom() - bs - tokens.px(4.f), bs, bs);
        sources.setBounds(m, fy + fh + tokens.px(39.f), w - 2 * m, tokens.px(82.f));
        mute.setBounds(m, sources.getBottom() + tokens.px(10.f), w - 2 * m, tokens.px(float(tokens.rowHeight)) + tokens.px(4.f));
        for (auto* f : { &faderA, &faderB }) f->resized();
    }
    Tokens tokens = Tokens::shell();
private:
    juce::Rectangle<int> rect(int index) const { return ezs041ListeningRects[index].scaled(tokens.scale); }
    bool modern = false;
    StripHeader header; Fader faderA, faderB; MixerPill btnA, btnB; SourceList sources; MixerPill mute;
    Active active = Active::a;
};

}  // namespace ez::ui
