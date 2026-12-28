#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>
#include "../EZMixerModels.h"
#include "../EZRack.h"
#include "../ui/All.h"

namespace ez {

// Text box that shows one line (a default device, an application name). Read-only.
class InfoBox final : public ui::Stateful<juce::Component>, public juce::SettableTooltipClient {
public:
    explicit InfoBox(const juce::String& accessibleName){setTitle(accessibleName);setWantsKeyboardFocus(false);}
    void setText(const juce::String& t){if (text!=t){text=t;setDescription(t);repaint();}}
    void useLegacyLook() { modern=false; repaint(); }
    juce::String getText()const{return text;}
    void setMixerText(const juce::String& t,const juce::String& glyph,bool available,bool well=false) {
        modern=true; icon=glyph; ready=available; recessed=well;
        setTooltip(t);
        setText(t);
    }
    void paint(juce::Graphics& g) override {
        auto b=getLocalBounds().toFloat().reduced(1.f);
        if (modern) {
            const auto fill=recessed?tokens.well:tokens.raised;
            ui::fillRound(g,b,tokens.radius*tokens.scale,fill);
            if (recessed) ui::strokeRound(g,b,tokens.radius*tokens.scale,tokens.edge,tokens.scale);
            if (icon.isNotEmpty()) {
                const auto glyph=b.withX(b.getX()+tokens.px(16)).withWidth(tokens.px(18));
                ui::drawMixerGlyph(g,icon,glyph.withSizeKeepingCentre(glyph.getWidth(),glyph.getWidth()),tokens.textMain);
                const auto status=b.withX(b.getRight()-tokens.px(30)).withWidth(tokens.px(20));
                const auto ink=ready && ui::contrastRatio(tokens.green,fill)>=3.0?tokens.green:tokens.textDim;
                ui::drawMixerGlyph(g,ready?"check":"minus",status.withSizeKeepingCentre(status.getWidth(),status.getWidth()),ink);
            }
            ui::drawText(g,text,b.withTrimmedLeft(tokens.px(icon.isEmpty()?8:49)).withTrimmedRight(tokens.px(icon.isEmpty()?8:33)),
                         tokens.ui(14),ready?tokens.textMain:tokens.textDim);
            return;
        }
        ui::paintSurface(g,b,tokens.radiusSmall,ui::Level::well,tokens);
        ui::paintEdge(g,b,tokens.radiusSmall,tokens.edge,1.f,tokens);
        ui::drawText(g,text,b.reduced(8.f*tokens.scale,0.f),tokens.ui(tokens.fontBody),tokens.textMain);
    }
private:
    juce::String text,icon;
    bool modern=false,ready=false,recessed=false;
};

}
