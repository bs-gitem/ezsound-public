// SPDX-License-Identifier: AGPL-3.0-or-later
// The window title bar and its three buttons.
#pragma once
#include "Ezs041Layout.h"
#include "MixerControls.h"

namespace ez {
class ConsoleChromeLook final : public juce::LookAndFeel_V4 {
public:
    ui::Tokens tokens=ui::Tokens::shell();

    void drawDocumentWindowTitleBar(DocumentWindow& window, Graphics& g, int w, int h,
        int, int, const Image*, bool) override {
        if (w<=0 || h<=0) return;
        g.setColour(tokens.id=="cyberpunk" ? tokens.raised.interpolatedWith(tokens.glow,.17f) : tokens.raised);
        g.fillRect(0,0,w,h);
        const auto layout=ui::Ezs041Layout::fromFrame(window.getLocalBounds(),0);
        const auto glyph=ui::ezs041ScaleRect(ui::ezs041ChromeRects[16].rect,layout.scale);
        ui::drawMixerGlyph(g,"audio-lines",glyph.toFloat(),tokens.textMain);
        ui::drawText(g,"EZ Sound",layout.bounds(ui::Ezs041RectId::titleBrand).toFloat(),tokens.ui(16),tokens.textMain);
    }

    Button* createDocumentWindowButton(int type) override {
        struct ChromeButton final : Button {
            ConsoleChromeLook& look;
            const int kind;
            ChromeButton(ConsoleChromeLook& owner,int type,const char* id,const char* name,int order)
                : Button(name),look(owner),kind(type) {
                setComponentID(id);setTitle(name);setTooltip(name);
                setWantsKeyboardFocus(true);setExplicitFocusOrder(order);
            }
            void paintButton(Graphics& g,bool hover,bool pressed) override {
                const auto& t=look.tokens;
                auto colour=t.textMain;
                if (hover || pressed) {
                    const auto fill=kind==DocumentWindow::closeButton?t.red:
                        t.raised.interpolatedWith(t.textMain,pressed?.20f:.12f);
                    g.setColour(fill);
                    g.fillAll();
                    colour=ui::textOn(fill,t);
                }
                const float size=t.px(ui::ezs041ChromeRects[25].rect.getWidth());
                const auto glyph=getLocalBounds().toFloat().withSizeKeepingCentre(size,size).reduced(t.scale);
                g.setColour(colour);
                const auto stroke=juce::jmax(1.f,2.f*t.scale);
                if (kind==DocumentWindow::minimiseButton)
                    g.drawLine(glyph.getX(),glyph.getCentreY(),glyph.getRight(),glyph.getCentreY(),stroke);
                else if (kind==DocumentWindow::closeButton) {
                    g.drawLine(glyph.getX(),glyph.getY(),glyph.getRight(),glyph.getBottom(),stroke);
                    g.drawLine(glyph.getRight(),glyph.getY(),glyph.getX(),glyph.getBottom(),stroke);
                } else if (getToggleState()) {
                    const float offset=glyph.getWidth()*.22f;
                    g.drawRect(glyph.withTrimmedLeft(offset).withTrimmedBottom(offset),stroke);
                    g.drawRect(glyph.withTrimmedTop(offset).withTrimmedRight(offset),stroke);
                } else g.drawRect(glyph,stroke);
                if (hasKeyboardFocus(false)) {
                    g.setColour(t.focus);
                    g.drawRect(getLocalBounds().toFloat().reduced(stroke),stroke);
                }
            }
        };
        if (type==DocumentWindow::minimiseButton) return new ChromeButton(*this,type,"minimize","Minimize",1);
        if (type==DocumentWindow::maximiseButton) return new ChromeButton(*this,type,"maximize","Maximize",2);
        return new ChromeButton(*this,type,"close","Close",3);
    }

    void positionDocumentWindowButtons(DocumentWindow& window,int,int,int,int,
        Button* minimize,Button* maximize,Button* close,bool) override {
        const auto layout=ui::Ezs041Layout::fromFrame(window.getLocalBounds(),0);
        using R=ui::Ezs041RectId;
        const auto place=[&](Button* button,R id) {
            if (!button) return;
            button->setWantsKeyboardFocus(true);
            button->setBounds(layout.bounds(id));
        };
        place(minimize,R::minimize);
        place(maximize,R::maximize);
        place(close,R::close);
        if (maximize) {
            const auto name=window.isFullScreen()?"Restore":"Maximize";
            maximize->setTitle(name);
            maximize->setTooltip(name);
        }
    }
};

}  // namespace ez
