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
#include "MixerPageRects.h"
#include "../EZEdition.h"

namespace ez {

class MixerBottomBar final : public juce::Component {
public:
    std::function<void(int mix)> onSubmix;                 // 0 Personal, 1 Audience
    std::function<void(int slot,int item)> onListeningPick; // slot 0/1, item index in the choices
    std::function<void(int slot)> onListeningSlot;          // badge click
    std::function<void(int item)> onAudiencePick;           // item index in the audience choices
    std::function<void(int tag)> onOutputType;              // 0 Not set, 1 Speakers, 2 Ears (saved settings keep ids 1, 2, 3)

    MixerBottomBar()
        : submixPersonal("Personal","Submix Personal"),submixAudience("Audience","Submix Audience"),
          rowA("A","Listening device A"),rowB("B","Listening device B"),rowAudience("","Audience mix device"),
          outputType("Output type") {
        setName("Mixer device bar");
        setTitle("Mixer device bar");
        submixPersonal.onClick=[this]{if(onSubmix)onSubmix(0);};
        submixAudience.onClick=[this]{if(onSubmix)onSubmix(1);};
        rowA.getDropDown().onChange=[this]{pick(0);};
        rowB.getDropDown().onChange=[this]{pick(1);};
        rowA.getBadge().onClick=[this]{if(onListeningSlot)onListeningSlot(0);};
        rowB.getBadge().onClick=[this]{if(onListeningSlot)onListeningSlot(1);};
        rowAudience.getDropDown().setTextWhenNothingSelected("Audience Mix");
        rowAudience.getDropDown().onChange=[this]{
            if(!quiet&&onAudiencePick&&rowAudience.getDropDown().getSelectedId()>0)onAudiencePick(rowAudience.getDropDown().getSelectedId()-1);
        };
        outputType.addItem("Not set",1);outputType.addItem("Speakers",2);outputType.addItem("Ears",3);
        outputType.setSelectedId(1,juce::dontSendNotification);
        outputType.onChange=[this]{if(!quiet&&onOutputType&&outputType.getSelectedId()>0)onOutputType(outputType.getSelectedId()-1);};
        outputType.setTooltip("Identify the Personal output as speakers or headphones (echo guard)");
        formatValue.setComponentID("audience.format");
        formatValue.setWantsKeyboardFocus(false);
        formatValue.setTitle("Audience channel format");
        formatValue.setText("Unavailable",juce::dontSendNotification);
        formatValue.setDescription("Unavailable");
        formatValue.setJustificationType(juce::Justification::centred);
        addChildComponent(formatValue);
    }
    void setTokens(const ui::Tokens& t){
        tokens=t;
        submixPersonal.accent=t.teal; submixAudience.accent=t.audience;
        formatValue.setFont(t.mono(14));
        formatValue.setColour(juce::Label::textColourId,t.textMain);
        submixPersonal.setTokens(t);submixAudience.setTokens(t);rowA.setTokens(t);rowB.setTokens(t);rowAudience.setTokens(t);outputType.setTokens(t);
        resized();repaint();
    }
    void setEzs041Layout(bool use = true) {
        modern=use;
        formatValue.setVisible(use);
        outputType.setMixerStyle(use);
        rowA.setMixerLayout(use?0:-1); rowB.setMixerLayout(use?1:-1); rowAudience.setMixerLayout(use?2:-1);
        submixPersonal.setMixerStyle(use,16,"headphones",22,false,17);
        submixAudience.setMixerStyle(use,16,"radio",22,false,17);
        submixPersonal.glow=submixAudience.glow=true;
        lastSignature.clear(); resized(); repaint();
    }
    // choices: device names. selectedA/B: index into choices or -1. Rebuilds the lists only when something changed.
    void show(const mixmodel::SubmixModel& submix,const mixmodel::ListeningDeviceModel& listening,
              const juce::StringArray& choices,int selectedA,int selectedB,
              const juce::StringArray& audienceChoices,int selectedAudience,int tag) {
        using Slot=mixmodel::ListeningDeviceModel::Slot;
        const auto signature=choices.joinIntoString("|")+"#"+juce::String(selectedA)+","+juce::String(selectedB)+"#"+
            audienceChoices.joinIntoString("|")+"#"+juce::String(selectedAudience)+"#"+juce::String(tag)+"#"+
            juce::String(int(submix.selected))+juce::String(listening.save());
        if (signature==lastSignature) return;
        lastSignature=signature;
        quiet=true;
        submixPersonal.setMode(submix.selected==mixmodel::SubmixModel::Mix::Personal?ui::PillButton::Mode::active:ui::PillButton::Mode::idle);
        submixAudience.setMode(submix.selected==mixmodel::SubmixModel::Mix::Audience?ui::PillButton::Mode::active:ui::PillButton::Mode::idle);
        fill(rowA,choices,selectedA,listening.isActive(Slot::A),listening.device(Slot::A));
        fill(rowB,choices,selectedB,listening.isActive(Slot::B),listening.device(Slot::B));
        if (modern && listening.muted) {
            const ui::MeterVisual muted{{},ui::MeterVisualState::muted,{}};
            rowA.getMeter().setVisual(muted); rowB.getMeter().setVisual(muted);
        }
        listeningMuted=listening.muted;
        auto& aud=rowAudience.getDropDown();
        aud.clear(juce::dontSendNotification);
        for (int i=0;i<audienceChoices.size();++i) aud.addItem(audienceChoices[i],i+1);
        if (selectedAudience>=0) aud.setSelectedId(selectedAudience+1,juce::dontSendNotification);
        if (modern) aud.setTooltip(selectedAudience>=0 && selectedAudience<audienceChoices.size()
                                   ?audienceChoices[selectedAudience]:juce::String("Select Audience Mix Device"));
        outputType.setSelectedId(juce::jlimit(0,2,tag)+1,juce::dontSendNotification);
        quiet=false;
        repaint();
    }
    void setMeterVisuals(const ui::MeterVisual& a,const ui::MeterVisual& b,const ui::MeterVisual& audience) {
        const ui::MeterVisual muted{{},ui::MeterVisualState::muted,{}};
        rowA.getMeter().setVisual(listeningMuted?muted:a);
        rowB.getMeter().setVisual(listeningMuted?muted:b);
        rowAudience.getMeter().setVisual(audience);
    }
    void setAudienceFormat(const juce::String& format) {
        if (audienceFormat==format) return;
        audienceFormat=format;
        formatValue.setText(format.isEmpty()?"Unavailable":format,juce::dontSendNotification);
        formatValue.setDescription(formatValue.getText());
        repaint(rect("audience.format"));
    }
    ui::DeviceRow& listeningRow(int slot){return slot==0?rowA:rowB;}
    ui::DeviceRow& audienceRow(){return rowAudience;}
    ui::PillButton& submixButton(int mix){return mix==0?submixPersonal:submixAudience;}
    juce::ComboBox& outputTypeBox(){return outputType;}
    // True when the short name "Output type" fits whole in the space left of the box (what paint() draws).
    bool outputTypeLabelShows()const{return outputTypeLabel.getWidth()>=int(std::ceil(tokens.ui(tokens.fontBody).getStringWidthFloat("Output type")));}
    void setMeters(float listening,float audience){
        rowA.getMeter().setLevels(listening,listening,listening,listening);
        rowB.getMeter().setLevels(0.f,0.f,0.f,0.f);
        rowAudience.getMeter().setLevels(audience,audience,audience,audience);
    }

    void paint(juce::Graphics& g) override {
        if (outputType.getParentComponent() == nullptr) return;   // Public has no device bar
        if (modern) { paintCards(g); return; }
        const auto heading=[&](const juce::String& text,juce::Rectangle<int> r){
            ui::drawHeader(g,text,r.toFloat(),tokens,tokens.fontBody+1.f,tokens.textMain,juce::Justification::centredLeft);
        };
        for (auto r : {submixBox,listeningBox,audienceBox}) {
            ui::paintSurface(g,r.toFloat(),tokens.radiusLarge,ui::Level::panel,tokens);
            ui::paintEdge(g,r.toFloat(),tokens.radiusLarge,tokens.raised,1.f,tokens);
        }
        heading("Submix",submixBox.withY(0).withHeight(tokens.px(22.f)).withTrimmedLeft(4));
        heading("Listening Device",listeningBox.withY(0).withHeight(tokens.px(22.f)).withTrimmedLeft(4));
        heading("Audience Mix Device",audienceBox.withY(0).withHeight(tokens.px(22.f)).withTrimmedLeft(4));
        ui::drawText(g,"Output type",outputTypeLabel.toFloat(),tokens.ui(tokens.fontBody),tokens.textDim,juce::Justification::centredLeft);
    }
    void resized() override {
        if (modern) {
            submixPersonal.setBounds(rect("submix.button.0")); submixAudience.setBounds(rect("submix.button.1"));
            rowA.setBounds(rect("listen.row.0")); rowB.setBounds(rect("listen.row.1"));
            rowAudience.setBounds(rect("audience.row")); outputType.setBounds(rect("listen.type"));
            outputTypeLabel=rect("listen.typeLabel");
            formatValue.setBounds(rect("audience.format"));
            juce::Component* ordered[]{&submixPersonal,&submixAudience,&rowA,&rowB,&outputType,&rowAudience};
            for(size_t i=0;i<std::size(ordered);++i) ordered[i]->setExplicitFocusOrder(int(i)+1);
            submixPersonal.setComponentID("submix.button.0"); submixAudience.setComponentID("submix.button.1");
            outputType.setComponentID("listen.type");
            return;
        }
        const int top=tokens.px(24.f),h=getHeight()-top,pad=tokens.px(8.f);
        submixBox={0,top,tokens.px(112.f),h};
        listeningBox={submixBox.getRight()+tokens.px(10.f),top,juce::jmax(tokens.px(360.f),getWidth()*45/100),h};
        audienceBox={listeningBox.getRight()+tokens.px(10.f),top,juce::jmax(tokens.px(260.f),getWidth()*30/100),h};
        auto sub=submixBox.reduced(pad);
        submixPersonal.setBounds(sub.removeFromTop(tokens.px(28.f)));sub.removeFromTop(tokens.px(6.f));
        submixAudience.setBounds(sub.removeFromTop(tokens.px(28.f)));
        auto lis=listeningBox.reduced(pad);
        const int row=tokens.px(30.f);
        rowA.setBounds(lis.removeFromTop(row));lis.removeFromTop(tokens.px(4.f));
        rowB.setBounds(lis.removeFromTop(row));lis.removeFromTop(tokens.px(4.f));
        auto typeRow=lis.removeFromTop(tokens.px(26.f)).withTrimmedLeft(tokens.px(36.f));
        outputTypeLabel=typeRow.removeFromLeft(tokens.px(92.f));
        outputType.setBounds(typeRow.withWidth(juce::jmin(180,typeRow.getWidth())));
        rowAudience.setBounds(audienceBox.reduced(pad).removeFromTop(row));
    }
    int idealHeight()const{return 0;}
    ui::Tokens tokens=ui::Tokens::shell();
private:
    juce::Rectangle<int> rect(std::string_view id) const {
        if (getWidth()>=tokens.px(1432)) return mixerPageRect(id).scaled(tokens.scale,226,568);
        // Keep the three groups in one row. Stack the submix buttons and give each selector its own lane.
        const int width=int(std::floor(float(getWidth())/tokens.scale));
        const int listenX=153, audienceX=width*63/100, listenWidth=audienceX-listenX-8;
        const int audienceWidth=width-audienceX;
        const ui::MixerRect compact[]{
            {"submix.card",0,0,145,116}, {"submix.glyph",10,9,20,20}, {"submix.heading",36,6,99,26},
            {"submix.button.0",9,36,127,32}, {"submix.button.1",9,74,127,32},
            {"listen.card",listenX,0,listenWidth,116},
            {"listen.glyph",listenX+9,9,20,20}, {"listen.heading",listenX+35,6,136,26},
            {"listen.row.0",listenX+9,38,listenWidth-18,30},
            {"listen.row.1",listenX+9,74,listenWidth-18,30},
            {"listen.typeLabel",listenX+176,8,72,24},
            {"listen.type",listenX+247,6,listenWidth-256,28},
            {"audience.card",audienceX,0,audienceWidth,116},
            {"audience.glyph",audienceX+9,9,20,20},
            {"audience.heading",audienceX+35,6,audienceWidth-44,26},
            {"audience.row",audienceX+9,38,audienceWidth-18,30},
            {"audience.formatLabel",audienceX+9,76,112,26},
            {"audience.format",audienceX+126,74,audienceWidth-135,30}
        };
        for (const auto& part:compact)
            if (id==part.id) return part.scaled(tokens.scale);
        return mixerPageRect(id).scaled(tokens.scale,226,568);
    }
    void paintCards(juce::Graphics& g) {
        for (const auto* id : {"submix.card","listen.card","audience.card"}) {
            const auto b=rect(id).toFloat();
            ui::paintSurface(g,b,tokens.radiusLarge,ui::Level::panel,tokens);
            ui::paintEdge(g,b,tokens.radiusLarge,tokens.edge,1.f,tokens);
        }
        const char* headings[]{"Submix","Listening Device","Audience Mix Device"};
        const char* prefixes[]{"submix","listen","audience"};
        const char* icons[]{"link","headphones","radio"};
        for (size_t i=0;i<std::size(headings);++i) {
            const std::string prefix=prefixes[i];
            ui::Icon::draw(g,icons[i],rect(prefix+".glyph").toFloat(),tokens.textMain);
            ui::drawHeader(g,headings[i],rect(prefix+".heading").toFloat(),tokens,20,tokens.textMain);
        }
        ui::drawText(g,"Output type",outputTypeLabel.toFloat(),tokens.ui(14),tokens.textDim);
        ui::drawText(g,"Channel format",rect("audience.formatLabel").toFloat(),tokens.ui(14),tokens.textDim);
        const auto format=rect("audience.format").toFloat();
        ui::paintSurface(g,format,tokens.radius,ui::Level::well,tokens);
        ui::paintEdge(g,format,tokens.radius,tokens.edge,1.f,tokens);
    }
    void fill(ui::DeviceRow& row,const juce::StringArray& choices,int selected,bool active,const mixmodel::Device& device){
        auto& d=row.getDropDown();
        d.clear(juce::dontSendNotification);
        for (int i=0;i<choices.size();++i) d.addItem(choices[i],i+1);
        if (selected>=0) d.setSelectedId(selected+1,juce::dontSendNotification);
        d.setTextColour(active?tokens.green:tokens.textMain);
        if (modern) {
            d.setTextColour(tokens.textMain);
            d.setTextWhenNothingSelected(device.id.empty()?"Select listening device":"Missing: "+juce::String(device.name));
            d.setTooltip(selected>=0&&selected<choices.size()?choices[selected]:d.getTextWhenNothingSelected());
            row.getBadge().setTooltip(d.getTooltip());
        }
        row.getBadge().setMode(active?ui::PillButton::Mode::active:ui::PillButton::Mode::idle);
    }
    void pick(int slot){
        auto& d=(slot==0?rowA:rowB).getDropDown();
        if(!quiet&&onListeningPick&&d.getSelectedId()>0)onListeningPick(slot,d.getSelectedId()-1);
    }
    ui::MixerPill submixPersonal,submixAudience;
    ui::DeviceRow rowA,rowB,rowAudience;
    ui::MixerDropDown outputType;
    juce::Rectangle<int> submixBox,listeningBox,audienceBox,outputTypeLabel;
    juce::String lastSignature;
    juce::Label formatValue;
    juce::String audienceFormat;
    bool quiet=false,modern=false,listeningMuted=false;
};

}
