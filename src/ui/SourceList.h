// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Draw.h"

namespace ez::ui {

// Dark list box under a strip: one small line per source (device or app). Read-only display.
class SourceList : public Stateful<juce::Component>, public juce::SettableTooltipClient,
                   private juce::ScrollBar::Listener {
public:
    explicit SourceList(const juce::String& accessibleName = "Sources") {
        setTitle(accessibleName); setWantsKeyboardFocus(false);
        scroll.addListener(this); scroll.setWantsKeyboardFocus(false);
        scroll.setAutoHide(false); addChildComponent(scroll);
        setDescription("No sources assigned"); setTooltip(getDescription());
    }
    ~SourceList() override { scroll.removeListener(this); }
    void setItems(const juce::StringArray& i) {
        if (items == i && getDescription().isNotEmpty()) return;
        items = i; setDescription(items.isEmpty() ? "No sources assigned" : items.joinIntoString(", "));
        setTooltip(getDescription()); resized(); repaint();
    }
    void setTokens(const Tokens& t) override { Stateful<juce::Component>::setTokens(t); resized(); }
    void setItemColour(juce::Colour c) { colour = c; repaint(); }
    void resized() override {
        const int row = juce::jmax(1,tokens.px(22));
        const int available = juce::jmax(0,getHeight()-tokens.px(10));
        overflow = items.size() > available / row;
        visibleRows = juce::jmax(1,(available-(overflow ? tokens.px(20) : 0))/row);
        first = juce::jlimit(0,juce::jmax(0,items.size()-visibleRows),first);
        scroll.setVisible(overflow);
        scroll.setBounds(getWidth()-tokens.px(13),tokens.px(4),tokens.px(10),juce::jmax(0,getHeight()-tokens.px(27)));
        scroll.setRangeLimits(0,juce::jmax(1,items.size()));
        scroll.setCurrentRange(first,visibleRows,juce::dontSendNotification);
        setWantsKeyboardFocus(overflow);
    }
    void paint(juce::Graphics& g) override {
        auto b = getLocalBounds().toFloat().reduced(1.f);
        paintSurface(g, b, tokens.radiusSmall, Level::well, tokens);
        paintEdge(g, b, tokens.radiusSmall, tokens.raised, 1.f, tokens);
        const float rowH = float(tokens.px(22.f));
        auto inner = b.reduced(6.f * tokens.scale, 4.f * tokens.scale);
        if (overflow) inner = inner.withTrimmedRight(tokens.px(12)).withTrimmedBottom(tokens.px(20));
        if (items.isEmpty()) drawText(g,"No sources assigned",inner,tokens.ui(tokens.fontSmall),tokens.textDim);
        for (int i=first; i<juce::jmin(items.size(),first+visibleRows); ++i) {
            if (inner.getHeight() < rowH) break;
            drawText(g, items[i], inner.removeFromTop(rowH), tokens.ui(tokens.fontSmall),
                     colour != juce::Colour() && contrastRatio(colour,tokens.well)>=4.5 ? colour : tokens.textMain);
        }
        if (overflow) drawText(g,juce::String(first+1)+"-"+juce::String(juce::jmin(items.size(),first+visibleRows))+" / "+juce::String(items.size())+"  Scroll",
            b.removeFromBottom(float(tokens.px(20))).reduced(6.f,0.f),tokens.ui(12),tokens.textDim);
        if (focused()) paintFocusRing(g,b,tokens.radiusSmall,tokens);
    }
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& wheel) override {
        if (!overflow || wheel.deltaY == 0.f) { juce::Component::mouseWheelMove(e,wheel); return; }
        move(wheel.deltaY > 0 ? -1 : 1);
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if (!overflow) return false;
        if (key==juce::KeyPress::upKey) move(-1);
        else if (key==juce::KeyPress::downKey) move(1);
        else if (key==juce::KeyPress::pageUpKey) move(-visibleRows);
        else if (key==juce::KeyPress::pageDownKey) move(visibleRows);
        else return false;
        return true;
    }
private:
    void move(int rows) {
        first=juce::jlimit(0,juce::jmax(0,items.size()-visibleRows),first+rows);
        scroll.setCurrentRangeStart(first,juce::dontSendNotification); repaint();
    }
    void scrollBarMoved(juce::ScrollBar*,double start) override { first=juce::roundToInt(start); repaint(); }
    juce::StringArray items;
    juce::Colour colour;
    juce::ScrollBar scroll{true};
    int first=0, visibleRows=1;
    bool overflow=false;
};

}  // namespace ez::ui
