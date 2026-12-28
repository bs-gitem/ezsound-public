// SPDX-License-Identifier: AGPL-3.0-or-later
// One LookAndFeel for the stock JUCE pieces (combo box, popup menu, scroll bar, tooltip, text editor,
// text button) so they match the library components.
#pragma once
#include "Draw.h"
#include "../EZEdition.h"

namespace ez::ui {

class Look : public juce::LookAndFeel_V4, private juce::Timer {
public:
    explicit Look(const Tokens& t = Tokens::shell()) { setTokens(t); }
    ~Look() override { stopTimer(); }

    void setTokens(const Tokens& t) {
        tokens = t;
        if (t.reducedMotion) {
            stopTimer();
            for (auto& s : states) { s.value = s.target; if (s.component != nullptr) s.component->repaint(); }
        }
        using C = juce::ResizableWindow;
        setColour(C::backgroundColourId, t.window);
        setColour(juce::ComboBox::backgroundColourId, t.well);
        setColour(juce::ComboBox::textColourId, t.textMain);
        setColour(juce::ComboBox::outlineColourId, t.edge);
        setColour(juce::ComboBox::arrowColourId, t.textDim);
        setColour(juce::PopupMenu::backgroundColourId, t.panel);
        setColour(juce::PopupMenu::textColourId, t.textMain);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, t.raised);
        setColour(juce::PopupMenu::highlightedTextColourId, textOn(t.raised,t));
        setColour(juce::TooltipWindow::backgroundColourId, t.raised);
        setColour(juce::TooltipWindow::textColourId, t.textMain);
        setColour(juce::TooltipWindow::outlineColourId, t.edge);
        setColour(juce::TextEditor::backgroundColourId, t.well);
        setColour(juce::TextEditor::textColourId, t.textMain);
        setColour(juce::TextEditor::outlineColourId, t.edge);
        setColour(juce::TextEditor::focusedOutlineColourId, t.focus);
        setColour(juce::TextEditor::highlightColourId, t.tealDeep);
        setColour(juce::TextButton::buttonColourId, t.raised);
        setColour(juce::TextButton::buttonOnColourId, t.tealDeep);
        setColour(juce::TextButton::textColourOffId, t.textMain);
        setColour(juce::TextButton::textColourOnId, t.textMain);
        setColour(juce::ScrollBar::thumbColourId, t.raised);
        setColour(juce::ScrollBar::backgroundColourId, t.well);
        setColour(juce::AlertWindow::backgroundColourId, t.panel);
        setColour(juce::AlertWindow::textColourId, t.textMain);
        setColour(juce::AlertWindow::outlineColourId, t.edge);
        setColour(juce::Slider::textBoxTextColourId, t.textMain);
        setColour(juce::Slider::textBoxBackgroundColourId, t.well);
        setColour(juce::Slider::textBoxOutlineColourId, t.edge);
    }

    juce::Font getComboBoxFont(juce::ComboBox& box) override { return bodyFont(0.f, box.getHeight()); }
    juce::Font getPopupMenuFont() override { return bodyFont(1.f); }
    juce::Font getTextButtonFont(juce::TextButton&, int height) override { return bodyFont(0.f, height); }
    juce::Font getAlertWindowTitleFont() override { return tokens.header(22); }
    juce::Font getAlertWindowMessageFont() override { return tokens.ui(15); }
    int getAlertWindowButtonHeight() override { return tokens.px(38); }
    void positionComboBoxText(juce::ComboBox& box,juce::Label& label) override {
        label.setBounds(tokens.px(10),0,juce::jmax(0,box.getWidth()-tokens.px(36)),box.getHeight());
        label.setFont(getComboBoxFont(box));
    }

    void drawComboBox(juce::Graphics& g, int w, int h, bool down, int, int, int, int, juce::ComboBox& box) override {
        auto b = juce::Rectangle<float>(0, 0, float(w), float(h));
        fillRound(g,b,tokens.radiusSmall,ezs041ControlFill(tokens,
                  box.findColour(juce::ComboBox::backgroundColourId),tokens.teal,box.isEnabled(),
                  activity(box,box.isMouseOver(true)?1.f:0.f),down || box.isPopupActive()));
        strokeRound(g, b, tokens.radiusSmall, box.hasKeyboardFocus(true) ? tokens.focus : tokens.edge, box.hasKeyboardFocus(true)?2.f:1.f);
        juce::Path p;
        auto c = juce::Point<float>(float(w) - 14.f, float(h) * 0.5f);
        p.addTriangle(c.x - 4.f, c.y - 2.f, c.x + 4.f, c.y - 2.f, c.x, c.y + 3.f);
        g.setColour(box.isEnabled() ? tokens.textDim : tokens.textDisabled);
        g.fillPath(p);
    }
    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override {
        auto r = b.getLocalBounds().toFloat();
        auto fill = b.getToggleState() ? tokens.raised.interpolatedWith(tokens.teal,.20f) : tokens.raised;
        fill = fill.interpolatedWith(tokens.textMain,.10f*activity(b,over?1.f:0.f));
        if (down) fill = fill.interpolatedWith(tokens.teal,.20f);
        fillRound(g, r, tokens.radiusSmall, b.isEnabled() ? fill : fill.withAlpha(0.5f));
        strokeRound(g,r,tokens.radiusSmall,b.getToggleState()?tokens.teal:tokens.edge,1.f);
        if (b.hasKeyboardFocus(false)) paintFocusRing(g, r.reduced(1.f), tokens.radiusSmall, tokens);
    }
    void drawButtonText(juce::Graphics& g,juce::TextButton& b,bool,bool) override {
        drawText(g,b.getButtonText(),b.getLocalBounds().toFloat().reduced(8.f,2.f),getTextButtonFont(b,b.getHeight()),
                 b.isEnabled()?tokens.textMain:tokens.textDisabled,juce::Justification::centred);
    }
    void drawToggleButton(juce::Graphics& g,juce::ToggleButton& b,bool over,bool down) override {
        auto bounds=b.getLocalBounds().toFloat();
        const float h=juce::jmin(float(tokens.px(22)),bounds.getHeight()-4.f);
        if (h <= 6.f) return;
        const auto track=juce::Rectangle<float>(h*1.8f,h).withPosition(2.f,(bounds.getHeight()-h)*.5f);
        const float amount=activity(b,b.getToggleState()?1.f:0.f);
        const auto fill=tokens.well.interpolatedWith(tokens.teal,amount);
        fillRound(g,track,h*.5f,b.isEnabled()?fill:tokens.well);
        strokeRound(g,track,h*.5f,tokens.edge,1.f);
        const auto dot=juce::Rectangle<float>(h-6.f,h-6.f).withPosition(track.getX()+3.f+(track.getWidth()-h)*amount,track.getY()+3.f);
        fillRound(g,dot,h*.5f,b.isEnabled()?textOn(fill,tokens):tokens.textDisabled);
        if (over || down) strokeRound(g,track.expanded(1.f),h*.5f,tokens.focus.withAlpha(.6f),1.f);
        drawText(g,b.getButtonText(),bounds.withTrimmedLeft(track.getRight()+8.f),bodyFont(0.f,b.getHeight()),b.isEnabled()?tokens.textMain:tokens.textDisabled);
        if (b.hasKeyboardFocus(false)) paintFocusRing(g,bounds.reduced(1.f),tokens.radiusSmall,tokens);
    }
    juce::Font bodyFont(float extra = 0.f, int controlHeight = 0) const {
        auto font = tokens.ui(tokens.fontBody + extra);
        const float minimum = controlHeight >= 42 ? 17.f : 13.f;
        return font.withHeight(juce::jmax(minimum,font.getHeight()));
    }
    void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,float pos,float start,float end,juce::Slider& slider) override {
        auto b=juce::Rectangle<float>(float(x),float(y),float(w),float(h)).reduced(5.f);
        const float diameter=juce::jmin(b.getWidth(),b.getHeight());
        if (diameter <= 4.f) return;
        b=b.withSizeKeepingCentre(diameter,diameter);
        paintDisc(g,b,tokens.raised,tokens,true);
        const float radius=diameter*.43f, angle=start+juce::jlimit(0.f,1.f,pos)*(end-start);
        juce::Path track, value;
        track.addCentredArc(b.getCentreX(),b.getCentreY(),radius,radius,0.f,start,end,true);
        value.addCentredArc(b.getCentreX(),b.getCentreY(),radius,radius,0.f,start,angle,true);
        const juce::PathStrokeType stroke(3.f*tokens.scale,juce::PathStrokeType::curved,juce::PathStrokeType::rounded);
        g.setColour(tokens.edge); g.strokePath(track,stroke);
        g.setColour(slider.isEnabled()?tokens.teal:tokens.textDisabled); g.strokePath(value,stroke);
        const auto centre=b.getCentre();
        const auto tip=centre+juce::Point<float>(std::sin(angle),-std::cos(angle))*(radius*.65f);
        g.setColour(tokens.textMain); g.drawLine({centre,tip},2.f*tokens.scale);
        paintHover(g,b,diameter*.5f,activity(slider,slider.isMouseOverOrDragging()?1.f:0.f),tokens,true);
        if (slider.hasKeyboardFocus(false)) paintFocusRing(g,b,diameter*.5f,tokens);
    }
    void drawLinearSlider(juce::Graphics& g,int x,int y,int w,int h,float pos,float minPos,float maxPos,
                          const juce::Slider::SliderStyle style,juce::Slider& slider) override {
        if (slider.isTwoValue() || slider.isThreeValue() || slider.isBar()) {
            juce::LookAndFeel_V4::drawLinearSlider(g,x,y,w,h,pos,minPos,maxPos,style,slider); return;
        }
        const bool vertical=slider.isVertical();
        const auto b=juce::Rectangle<float>(float(x),float(y),float(w),float(h));
        const auto track=vertical?b.withSizeKeepingCentre(4.f*tokens.scale,b.getHeight()):b.withSizeKeepingCentre(b.getWidth(),4.f*tokens.scale);
        fillRound(g,track,2.f,tokens.well);
        fillRound(g,vertical?track.withTop(pos):track.withRight(pos),2.f,slider.isEnabled()?tokens.teal:tokens.textDisabled);
        const auto centre=vertical?juce::Point<float>(track.getCentreX(),pos):juce::Point<float>(pos,track.getCentreY());
        const auto cap=juce::Rectangle<float>(16.f*tokens.scale,16.f*tokens.scale).withCentre(centre);
        paintCap(g,cap,tokens,slider.isMouseOverOrDragging(),slider.isEnabled());
        paintHover(g,cap,tokens.radiusSmall,activity(slider,slider.isMouseOverOrDragging()?1.f:0.f),tokens);
        if (slider.hasKeyboardFocus(false)) paintFocusRing(g,cap.expanded(2.f),tokens.radiusSmall,tokens);
    }
    void drawScrollbar(juce::Graphics& g, juce::ScrollBar& bar, int x, int y, int w, int h, bool vertical, int pos,
                       int size, bool over, bool) override {
        g.fillAll(tokens.well);
        auto thumb = vertical ? juce::Rectangle<float>(float(x) + 2, float(y + pos), float(w) - 4, float(size))
                              : juce::Rectangle<float>(float(x + pos), float(y) + 2, float(size), float(h) - 4);
        if (thumb.isEmpty()) return;
        const auto fill = tokens.edge.interpolatedWith(tokens.teal,hoverAmount(bar,over));
        fillRound(g, thumb, 4.f, fill);
        if (juce::jmax(thumb.getWidth(),thumb.getHeight()) >= 22.f) {
            g.setColour(textOn(fill,tokens).withAlpha(.68f));
            const auto grip = vertical ? thumb.withSizeKeepingCentre(4.f,1.f)
                                       : thumb.withSizeKeepingCentre(1.f,4.f);
            for (int i=-1; i<=1; ++i)
                g.fillRect(grip.translated(vertical ? 0.f : 3.f*float(i),vertical ? 3.f*float(i) : 0.f));
        }
    }
    void drawTooltip(juce::Graphics& g, const juce::String& text, int w, int h) override {
        auto b = juce::Rectangle<float>(0, 0, float(w), float(h));
        fillRound(g, b, tokens.radiusSmall, tokens.raised);
        strokeRound(g, b, tokens.radiusSmall, tokens.edge, 1.f);
        auto layout=tooltipLayout(text);
        layout.draw(g,b.reduced(10.f,6.f));
    }
    juce::Rectangle<int> getTooltipBounds(const juce::String& text,juce::Point<int> point,juce::Rectangle<int> parent) override {
        auto layout=tooltipLayout(text);
        return juce::Rectangle<int>(point.x+14,point.y+18,int(std::ceil(layout.getWidth()))+20,int(std::ceil(layout.getHeight()))+12).constrainedWithin(parent);
    }
    void fillTextEditorBackground(juce::Graphics& g, int w, int h, juce::TextEditor& e) override {
        fillRound(g, { 0.f, 0.f, float(w), float(h) }, tokens.radiusSmall, e.findColour(juce::TextEditor::backgroundColourId));
    }
    void drawTextEditorOutline(juce::Graphics& g, int w, int h, juce::TextEditor& e) override {
        auto focus = e.hasKeyboardFocus(true);
        strokeRound(g, { 0.f, 0.f, float(w), float(h) }, tokens.radiusSmall, focus ? tokens.focus : tokens.edge,
                    focus ? tokens.focusWidth : 1.f);
    }
    void drawPopupMenuBackground(juce::Graphics& g, int w, int h) override {
        auto b = juce::Rectangle<float>(0, 0, float(w), float(h));
        fillRound(g, b, tokens.radiusSmall, tokens.panel);
        strokeRound(g, b, tokens.radiusSmall, tokens.edge, 1.f);
    }

private:
    juce::TextLayout tooltipLayout(const juce::String& text) const {
        juce::AttributedString a;
        a.append(text,tokens.ui(tokens.fontBody),tokens.textMain);
        a.setWordWrap(juce::AttributedString::byWord);
        juce::TextLayout layout; layout.createLayout(a,320.f*tokens.scale); return layout;
    }
protected:
    const Tokens& lookTokens() const noexcept { return tokens; }
    float hoverAmount(juce::Component& c,bool hovered) { return activity(c,hovered ? 1.f : 0.f); }

private:
    struct State {
        juce::Component::SafePointer<juce::Component> component;
        float value=0, from=0, target=0;
        double start=0;
    };
    float activity(juce::Component& c,float target) {
        for (auto it=states.begin(); it!=states.end();) {
            if (it->component==nullptr) it=states.erase(it); else ++it;
        }
        auto it=std::find_if(states.begin(),states.end(),[&](const State& s){return s.component.getComponent()==&c;});
        if (it==states.end()) { states.push_back({&c,target,target,target,0}); return target; }
        if (tokens.reducedMotion || !c.isShowing()) it->value=it->target=target;
        else if (target!=it->target) {
            it->from=it->value; it->target=target; it->start=juce::Time::getMillisecondCounterHiRes(); startTimerHz(60);
        }
        return it->value;
    }
    void timerCallback() override {
        bool pending=false;
        const double now=juce::Time::getMillisecondCounterHiRes();
        for (auto& s:states) {
            if (s.component==nullptr || s.value==s.target) continue;
            const float p=s.component->isShowing()?juce::jlimit(0.f,1.f,float((now-s.start)/juce::jmax(1,tokens.motionMs))):1.f;
            s.value=p>=1.f?s.target:s.from+(s.target-s.from)*(1.f-std::pow(1.f-p,3.f));
            s.component->repaint(); pending |= p<1.f;
        }
        if (!pending) stopTimer();
    }
    std::vector<State> states;
    Tokens tokens;
};

}  // namespace ez::ui
