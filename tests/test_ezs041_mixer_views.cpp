// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../src/DataFolder.h"
#include "../src/EZMixerPage.h"
#include <iostream>
#include <type_traits>

namespace {
using namespace ez;
using juce::Rectangle;

struct Checks {
    int failures=0;
    void expect(bool ok,const char* detail) {
        if (!ok) { std::cerr << detail << '\n'; ++failures; }
    }
};

juce::Component* find(juce::Component& root,const juce::String& id) {
    if (root.getComponentID()==id) return &root;
    for (auto* child:root.getChildren())
        if (auto* match=find(*child,id)) return match;
    return nullptr;
}

std::vector<Rectangle<int>> boundsOf(const juce::Component& root) {
    std::vector<Rectangle<int>> result{root.getBounds()};
    for (const auto* child:root.getChildren()) {
        const auto bounds=boundsOf(*child);
        result.insert(result.end(),bounds.begin(),bounds.end());
    }
    return result;
}

bool closeColour(juce::Colour a,juce::Colour b) {
    return std::abs(int(a.getRed())-int(b.getRed()))<=2
        && std::abs(int(a.getGreen())-int(b.getGreen()))<=2
        && std::abs(int(a.getBlue())-int(b.getBlue()))<=2;
}

void glassAndMeters(Checks& check,const juce::File& output) {
    themeIndex=themeIndexFor("cyberpunk");
    controlMotion=false;
    controlCharacters=false;
    RackChannel mic("Mic","mic",1);
    mic.setEzs041Layout();
    mic.setSize(140,370);
    liquidGlass=false;
    const auto matte=currentTokens();
    mic.setMixerTokens(matte);
    const auto before=boundsOf(mic);
    const auto off=mic.createComponentSnapshot(mic.getLocalBounds(),false);
    liquidGlass=true;
    const auto glass=currentTokens();
    mic.setMixerTokens(glass);
    const auto on=mic.createComponentSnapshot(mic.getLocalBounds(),false);
    check.expect(before==boundsOf(mic),"Glass changed strip or child bounds");
    check.expect(glass.id==matte.id && glass.surface==matte.surface && glass.edge==matte.edge && glass.glow==matte.glow,
                 "Glass changed theme identity or treatment");
    check.expect(glass.panel==matte.panel.interpolatedWith(matte.textMain,.12f)
                 && glass.raised==matte.raised.interpolatedWith(matte.textMain,.12f),"Glass colour transformation");
    const auto save=[&](const juce::Image& image,const char* name) {
        juce::MemoryOutputStream encoded;
        const bool ok=juce::PNGImageFormat().writeImageToStream(image,encoded);
        const auto file=output.getChildFile(name);
        check.expect(ok && file.replaceWithData(encoded.getData(),encoded.getDataSize()),"Could not save strip PNG");
        return juce::SHA256(encoded.getData(),encoded.getDataSize());
    };
    const auto matteHash=save(off,"B-glass-off.png"), glassHash=save(on,"B-glass-on.png");
    check.expect(matteHash!=glassHash,"Glass and matte PNG SHA256 matched");
    check.expect(off.getBounds()==Rectangle<int>(0,0,140,370) && on.getBounds()==off.getBounds(),"Unexpected crop size");
    check.expect(closeColour(off.getPixelAt(30,10),matte.channel(ui::Channel::system).header)
                 && closeColour(on.getPixelAt(30,10),glass.channel(ui::Channel::system).header),
                 "Glass or matte strip header sample outside RGB tolerance");
    const auto mattePixel=off.getPixelAt(30,10), glassPixel=on.getPixelAt(30,10);
    const auto delta=juce::jmax(std::abs(int(glassPixel.getRed())-int(mattePixel.getRed())),
                                std::abs(int(glassPixel.getGreen())-int(mattePixel.getGreen())),
                                std::abs(int(glassPixel.getBlue())-int(mattePixel.getBlue())));
    check.expect(delta>=8,"Glass panel sample changed by less than eight RGB levels");
    std::cout << "panel matte " << matte.panel.toDisplayString(false) << ' ' << matteHash.toHexString()
              << "\npanel glass " << glass.panel.toDisplayString(false) << ' ' << glassHash.toHexString() << '\n';

    auto& fader=mic.personalUi();
    check.expect(fader.getBounds()==Rectangle<int>(8,88,57,153),"Personal fader geometry");
    check.expect(fader.yForValue(0)==148 && fader.yForValue(1)==36,"Personal fader cap travel");
    auto& meter=fader.getMeter();
    ui::MeterVisual signal{{{{.90f,.95f,true,true},{.80f,.82f,true,false}}},ui::MeterVisualState::active,"Source level before send gain"};
    ui::Meter::resetTestCounters();
    meter.setVisual(signal);
    check.expect(meter.segmentCount(0)==23 && meter.litCount(0)==19 && meter.litCount(1)==16,"Cyberpunk stereo segments");
    check.expect(meter.paintGeometry().lanes[1]==Rectangle<int>(8,0,6,141),"Right meter-local lane bounds");
    int cleared=-1;
    meter.onClearClip=[&](int lane){cleared=lane;};
    meter.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    check.expect(cleared==0,"Clip clear lane");
    meter.setVisual({{},ui::MeterVisualState::muted,{}});
    check.expect(meter.getDescription()=="Muted" && meter.litCount(0)==0,"Muted meter state");
    juce::Image pixels(juce::Image::ARGB,meter.getWidth(),meter.getHeight(),true);
    juce::Graphics paint(pixels);
    meter.paint(paint);
    check.expect(ui::Meter::paintFrameCount()==1 && ui::Meter::styleFallbackCount()==0
                 && ui::Meter::meterTriggeredRackInvalidations()==0,"Meter counters");
    signal.lanes[1]={};
    meter.setVisual(signal);
    check.expect(meter.litCount(0)==19 && meter.litCount(1)==0
                 && meter.getDescription().contains("Mono level. Stereo unavailable"),"Mono fallback");
    mic.lockStrip(true);
    const auto lockedGain=fader.getValue();
    fader.setAccValue(.4);
    check.expect(fader.getValue()==lockedGain && !fader.keyPressed(juce::KeyPress(juce::KeyPress::downKey)),
                 "Locked fader accepted input");

    RackListening listening;
    listening.setEzs041Layout();
    listening.setSize(171,370);
    check.expect(listening.faderA().getBounds()==Rectangle<int>(21,91,57,183)
                 && listening.faderB().getBounds()==Rectangle<int>(91,91,57,183)
                 && listening.faderA().yForValue(0)==177 && listening.faderA().yForValue(1)==36,
                 "Listening fader geometry and travel");
}

// The dark fader of a muted or no-app strip keeps 3:1 in every theme. The old 60% blend must still be under 3:1
// somewhere, so this check can fail.
void darkFaders(Checks& check) {
    int oldBlendFails=0;
    for (const auto& id : ui::Tokens::themeIds()) {
        const auto t=ui::Tokens::forTheme(id);
        for (const auto& c : t.channels) {
            const auto cap=id=="cyberpunk" || t.capStyle==ui::CapStyle::glowBar ? c.line : t.capFill;
            const bool edged=t.capOutlined && ui::readsInWell(t.edge,t,c);
            check.expect(ui::readsInWell(ui::stripDimmed(c.line,t,c),t,c),("Dark track under 3:1: "+id).toRawUTF8());
            check.expect(edged || ui::readsInWell(ui::stripDimmedCap(cap,t,c),t,c),("Dark cap under 3:1: "+id).toRawUTF8());
            if (!ui::readsInWell(c.line.interpolatedWith(c.well,.6f),t,c)) ++oldBlendFails;
        }
    }
    check.expect(oldBlendFails>0,"The 60% blend no longer fails: this check proves nothing");
}


void lowerViews(Checks& check) {
    MixerBottomBar bar;
    bar.setEzs041Layout();
    bar.setSize(1432,116);
    check.expect(bar.listeningRow(0).getDropDown().getBounds()==Rectangle<int>(41,0,230,31),"Listening selector bounds");
    check.expect(bar.audienceRow().getMeter().getBounds()==Rectangle<int>(230,0,128,33),"Audience meter bounds");

    MixerTabs tabs;
    tabs.setEzs041Layout();
    tabs.setSize(1432,217);
    tabs.tabBar().setSelected(1);
    auto& pane=tabs.routingPane();
    using Group=RoutingPane::Group;
    std::vector<RoutingPane::Row> rows;
    for (int i=0;i<15;++i) {
        const auto id="test-"+std::to_string(i);
        rows.push_back({id,i==0?Group::recording:i<3?Group::playback:Group::applications,juce::String(id),
                        {},{},i==0?std::optional<std::string>{"mic"}:std::nullopt});
    }
    pane.setRows(std::move(rows));
    mixmodel::RoutingTableModel model;
    pane.show(model,{});
    auto* viewport=dynamic_cast<juce::Viewport*>(find(pane,"routing.body"));
    auto* header=find(pane,"routing.header");
    auto* third=find(pane,"routing.row.test-2");
    check.expect(pane.getBounds()==Rectangle<int>(0,42,1432,175),"Shared tab panel rect");
    check.expect(viewport!=nullptr && viewport->getBounds()==Rectangle<int>(10,40,1412,125)
                 && header!=nullptr && header->getBounds()==Rectangle<int>(10,10,1412,30),"Routing sticky header/body rects");
    check.expect(third!=nullptr && third->getY()==106 && 125-third->getY()==19,"Routing top viewport row crop");
    auto* input=find(pane,"routing.row.test-0.input");
    check.expect(input!=nullptr && !input->getWantsKeyboardFocus(),"Routing input became editable");
    auto* mapped=pane.cell(0,0);
    auto* unmapped=pane.cell(1,0);
    check.expect(mapped && mapped->isEnabled() && unmapped && !unmapped->isEnabled(),"Routing capability gating");
    int toggles=0;
    pane.onToggle=[&](const std::string& source,const std::string& bus,bool on){
        ++toggles;
        check.expect(source=="mic" && bus=="personal" && on,"Noncanonical routing event");
        model.set(source,bus,on);
        pane.show(model,{});
    };
    if (mapped && mapped->onClick) mapped->onClick();
    check.expect(toggles==1 && model.get("mic","personal").value_or(false)
                 && !model.get("mic","audience").value_or(true) && mapped==pane.cell(0,0),"Routing change or control retention");
    if (viewport && header) {
        const auto before=header->getBounds();
        viewport->setViewPosition(0,1000);
        check.expect(viewport->getViewPositionY()>0 && header->getBounds()==before
                     && find(pane,"routing.row.test-14")!=nullptr,"Routing list scroll and sticky header");
    }
}
}

int main() {
    if (!ezs::dataFolderIsRedirected()) {
        std::cerr << "EZSOUND_DATA_DIR must name an absolute disposable fixture directory\n";
        return 2;
    }
    const auto output=ezs::redirectedDataFolder();
    if (!output.isDirectory()) return 2;
    juce::ScopedJuceInitialiser_GUI juce;
    Checks checks;
    glassAndMeters(checks,output);
    darkFaders(checks);
    lowerViews(checks);
    return checks.failures==0?0:2;
}
