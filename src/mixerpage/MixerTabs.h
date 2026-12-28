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
#include "AssignmentsPane.h"
#include "RoutingPane.h"
#include "../EZEdition.h"

namespace ez {

class MixerTabs final : public juce::Component {
public:
    MixerTabs() : tabs(juce::StringArray{"Assignments","Routing Table"}) {
        setTitle("Mixer tabs");
        addAndMakeVisible(assignments);addChildComponent(routing);   // Public has no routing table, so no tab row
        tabs.onChange=[this](int i){
            juce::ignoreUnused(i);
        };
        tabs.setExplicitFocusOrder(1);
        assignments.setExplicitFocusOrder(2); routing.setExplicitFocusOrder(2);
    }
    void setTokens(const ui::Tokens& t){
        tokens=t; tabs.setTokens(t); assignments.setTokens(t); routing.setTokens(t);
        if (t.reducedMotion) pageMotion.settle();
        resized(); repaint();
    }
    void setEzs041Layout() {
        if (modern) return;
        modern=true;
        assignments.setEzs041Layout(); routing.setEzs041Layout();
        const auto base=[](std::string_view id){
            const auto it=std::find_if(std::begin(ui::ezs041ChromeRects),std::end(ui::ezs041ChromeRects),
                [id](const auto& entry){return id==entry.id;});
            const auto origin=ui::ezs041ChromeRects[12].rect.getPosition();
            return it->rect.translated(-origin.x,-origin.y);
        };
        tabs.setEzs041Tabs({base("tabs.0"),base("tabs.1")},{"copy","link"},18.f,"mixer.tab");
        resized();
    }
    ui::TabBar& tabBar(){return tabs;}
    AssignmentsPane& assignmentsPane(){return assignments;}
    RoutingPane& routingPane(){return routing;}
    int idealHeight()const{return modern?tokens.px(217):tokens.px(float(tokens.tabHeight))+tokens.px(260.f);}
    void resized() override {
        if (modern) {
            const auto rect=[this](std::string_view id){return mixerPageRect(id).scaled(tokens.scale,226,702);};
            tabs.setBounds(rect("mixer.tabs"));
            const auto panel=rect("mixer.panel");
            assignments.setBounds(panel); routing.setBounds(panel);
            assignments.setBounds(rect("mixer.tabs").getUnion(panel));
            return;
        }
        auto b=getLocalBounds();
        tabs.setBounds(b.removeFromTop(tokens.px(float(tokens.tabHeight))).withWidth(juce::jmin(getWidth(),tokens.px(360.f))));
        assignments.setBounds(b);routing.setBounds(b);
        assignments.setBounds(getLocalBounds());
    }
    ui::Tokens tokens=ui::Tokens::shell();
private:
    ui::PageMotion pageMotion;
    ui::TabBar tabs;
    AssignmentsPane assignments;
    RoutingPane routing;
    bool modern=false;
};

}
