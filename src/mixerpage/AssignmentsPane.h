#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>
#include "../EZEdition.h"
#include "../EZMixerModels.h"
#include "../EZRack.h"
#include "../ui/All.h"
#include "MixerPageRects.h"
#include "MixerListViewport.h"
#include "InfoBox.h"

namespace ez {

class AssignmentsPane final : public juce::Component {
public:
    std::function<void(const std::string& exe,const std::optional<std::string>& stripId)> onAppAction;
    void setAppTargets(std::vector<std::pair<std::string,juce::String>> targets) {
        appTargets=std::move(targets);
        if (modern) updateApps();
    }
    void setEzs041Layout(bool use = true) {
        modern=use;
        appList.setVisible(true);
        show(latest);
        resized(); repaint();
    }
    AssignmentsPane() {
        setTitle("Assignments");
        appList.setViewedComponent(&appContent,false);
        appList.setComponentID("assignments.applications");
        addAndMakeVisible(appList);
        addAndMakeVisible(empty);
        empty.setText("Play a sound in the app, or type its .exe file name to assign it.",juce::dontSendNotification);
    }
    void setTokens(const ui::Tokens& t){
        tokens=t;
        empty.setColour(juce::Label::textColourId,t.textMain);
        for (auto& entry:apps) entry.second->setTokens(t);
        resized();repaint();
    }
    void show(const mixmodel::AssignmentsModel& model){
        if (&latest!=&model) latest=model;
        updateApps();
    }
    int rowCount()const{return int(apps.size());}
    void paint(juce::Graphics& g) override {
        auto b=getLocalBounds().toFloat();
        ui::paintSurface(g,b,tokens.radiusLarge,ui::Level::panel,tokens);
        ui::paintEdge(g,b,tokens.radiusLarge,modern?tokens.edge:tokens.raised,1.f,tokens);
        ui::drawHeader(g,"Apps by channel",getLocalBounds().reduced(tokens.px(12.f),0)
            .withHeight(tokens.px(35.f)).toFloat(),tokens,16,tokens.textMain);
    }
    void resized() override {
        layoutColumns();
    }
    ui::Tokens tokens=ui::Tokens::shell();
private:
    juce::Label empty;
    mixmodel::AssignmentsModel latest;
    juce::Component appContent;
    MixerListViewport appList;
    std::map<std::string,std::unique_ptr<ui::MixerPill>> apps;
    std::vector<std::pair<std::string,juce::String>> appTargets;
    bool modern=false;

    void layoutColumns() {
        auto area=getLocalBounds().reduced(tokens.px(12.f),0);
        area.removeFromTop(tokens.px(35.f));
        appList.setBounds(area);
        empty.setBounds(area.removeFromTop(tokens.px(32.f)));
        empty.setVisible(apps.empty());
        const int rowWidth=appList.getMaximumVisibleWidth();
        int i=0;
        for (auto& entry:apps) {
            auto& button=*entry.second;
            const int top=tokens.px(float(i*33));
            button.setBounds(tokens.px(2),top,rowWidth-tokens.px(4),tokens.px(float((i+1)*33))-top);
            button.setExplicitFocusOrder(++i);
        }
        appContent.setSize(rowWidth,tokens.px(float(i*33)));
    }
    void updateApps() {
        const auto position=appList.getViewPosition();
        const auto& entries=latest.applications();
        for (auto it=apps.begin();it!=apps.end();) {
            if (!entries.count(it->first)) it=apps.erase(it);
            else ++it;
        }
        for (const auto& [exe,id]:entries) {
            auto& button=apps[exe];
            if (!button) {
                button=std::make_unique<ui::MixerPill>("","Application assignment");
                button->setMixerStyle(true,14,"monitor",18,false,16);
                button->setTrailingGlyph("more-horizontal");
                button->setComponentID("assignments.app."+juce::String(exe));
                button->onClick=[this,exe]{openAppMenu(exe);};
                appContent.addAndMakeVisible(*button);
            }
            const auto target=std::find_if(appTargets.begin(),appTargets.end(),[&](const auto& pair){return pair.first==id;});
            const auto label=juce::String(exe)+" in "+(target==appTargets.end()?juce::String(id):target->second);
            if (button->getTitle()!=label) {
                button->setTitle(label); button->setTooltip(label);
                button->setMixerLabel(label);
            }
            button->setTokens(tokens);
        }
        layoutColumns(); appList.setViewPosition(position); repaint();
    }
    void openAppMenu(const std::string& exe) {
        auto found=apps.find(exe);
        if (found==apps.end()) return;
        juce::PopupMenu menu,assign;
        std::vector<std::string> targetIds;
        for (const auto& [id,label]:appTargets) {
            targetIds.push_back(id);
            assign.addItem(int(targetIds.size())+1,label);
        }
        menu.addSubMenu("Move to channel",assign,!targetIds.empty() && bool(onAppAction));
        menu.addItem(1,"Remove app from channel",bool(onAppAction));
        juce::Component::SafePointer<AssignmentsPane> safe(this);
        auto focus=juce::Component::SafePointer<ui::MixerPill>(found->second.get());
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(focus.getComponent()),[safe,focus,exe,targetIds](int item){
            if (!safe || !focus) return;
            focus->grabKeyboardFocus();
            if (!safe->onAppAction || item<1 || item>int(targetIds.size())+1) return;
            safe->onAppAction(exe,item==1?std::nullopt:std::optional<std::string>{targetIds[size_t(item-2)]});
        });
    }
};

}
