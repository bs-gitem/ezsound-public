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
#include "MixerListViewport.h"
#include "InfoBox.h"

namespace ez {

class RoutingPane final : public juce::Component {
public:
    enum class Group { recording, playback, applications };
    struct Row {
        std::string rowId;
        Group group;
        juce::String label,iconId,inputDescription;
        std::optional<std::string> sourceId;
    };
    void setRows(std::vector<Row> rows) {
        if (rows.size()==displayRows.size() && std::equal(rows.begin(),rows.end(),displayRows.begin(),
            [](const Row& a,const Row& b){
                return a.rowId==b.rowId && a.group==b.group && a.label==b.label
                    && a.iconId==b.iconId && a.inputDescription==b.inputDescription && a.sourceId==b.sourceId;
            })) return;
        displayRows=std::move(rows);
        if (modern) rebuildTable();
    }
    void setEzs041Layout(bool use = true) {
        if (modern==use) return;
        modern=use;
        modernSignature.clear();
        table.setVisible(use);
        for (auto& c:cells) c->setVisible(!use);
        if (use) rebuildTable();
        else { lastSignature.clear(); show(latest,names); }
        resized(); repaint();
    }
    std::function<void(const std::string& source,const std::string& mix,bool on)> onToggle;
    RoutingPane(){
        setTitle("Routing table");
        table.setViewedComponent(&tableContent,false);
        table.setComponentID("routing.body");
        header.setComponentID("routing.header");
        addChildComponent(header); addChildComponent(table);
    }
    void setTokens(const ui::Tokens& t){
        tokens=t;
        for(auto& c:cells)c->setTokens(t);
        for(auto& row:tableLines) {
            row->input.setTokens(t); row->more.setTokens(t);
            for (auto& send:row->sends) send.setTokens(t);
            row->repaint();
        }
        resized(); header.repaint(); repaint();
    }
    void show(const mixmodel::RoutingTableModel& model,const juce::StringArray& sourceNames){
        const auto sig=juce::String(model.save());
        if (modern) {
            if (sig==modernSignature) return;
            modernSignature=sig;
            if (&model!=&latest) latest=model;
            syncTable();
            return;
        }
        if (&model!=&latest) latest=model;
        if (sig==lastSignature && sourceNames.joinIntoString("|")==lastNames) return;
        lastSignature=sig;lastNames=sourceNames.joinIntoString("|");
        cells.clear();rowIds.clear();colIds.clear();names=sourceNames;
        rowIds=model.sources();colIds=model.mixes();
        for (std::size_t r=0;r<rowIds.size();++r) for (std::size_t c=0;c<colIds.size();++c) {
            auto cell=std::make_unique<ui::PillButton>("",juce::String(rowIds[r])+" to "+juce::String(colIds[c]));
            const bool on=model.get(rowIds[r],colIds[c]).value_or(false);
            cell->setMode(on?ui::PillButton::Mode::active:ui::PillButton::Mode::idle);
            cell->setLabel(on?"On":"Off");
            cell->setTokens(tokens);
            cell->onClick=[this,r,c,raw=cell.get()]{
                const bool now=raw->getMode()==ui::PillButton::Mode::idle;
                if(onToggle)onToggle(rowIds[r],colIds[c],now);
            };
            addAndMakeVisible(*cell);cells.push_back(std::move(cell));
        }
        resized();repaint();
    }
    int cellCount()const{return modern?int(tableLines.size())*2-int(groupCount)*2:int(cells.size());}
    ui::PillButton* cell(int r,int c){
        if (modern) {
            if (r<0 || c<0 || c>=2) return nullptr;
            for (const auto& line:tableLines)
                if (line->row && r--==0) return &line->sends[size_t(c)];
            return nullptr;
        }
        const auto i=std::size_t(r)*colIds.size()+std::size_t(c);return i<cells.size()?cells[i].get():nullptr;}
    void paint(juce::Graphics& g) override {
        auto b=getLocalBounds().toFloat();
        ui::paintSurface(g,b,tokens.radiusLarge,ui::Level::panel,tokens);
        ui::paintEdge(g,b,tokens.radiusLarge,modern?tokens.edge:tokens.raised,1.f,tokens);
        if (modern) return;
        const int colW=colWidth();
        for (std::size_t c=0;c<colIds.size();++c)
            ui::drawHeader(g,juce::String(colIds[c]).replace("_"," "),{float(labelW()+int(c)*colW),float(tokens.px(6.f)),float(colW),float(tokens.px(22.f))},tokens,tokens.fontSmall+1.f,tokens.teal,juce::Justification::centred);
        for (std::size_t r=0;r<rowIds.size();++r)
            ui::drawText(g,int(r)<names.size()?names[int(r)]:juce::String(rowIds[r]),{float(tokens.px(12.f)),float(top()+int(r)*rowH()),float(labelW()-tokens.px(12.f)),float(rowH())},tokens.ui(tokens.fontBody),tokens.textMain);
    }
    void resized() override {
        header.setVisible(modern);
        if (modern) { layoutTable(); return; }
        for (std::size_t r=0;r<rowIds.size();++r) for (std::size_t c=0;c<colIds.size();++c)
            cells[r*colIds.size()+c]->setBounds(labelW()+int(c)*colWidth()+tokens.px(8.f),top()+int(r)*rowH()+tokens.px(2.f),colWidth()-tokens.px(16.f),rowH()-tokens.px(4.f));
    }
    int idealHeight()const{return modern?tokens.px(175):top()+int(rowIds.size())*rowH()+tokens.px(8.f);}
    ui::Tokens tokens=ui::Tokens::shell();
private:
    int labelW()const{return tokens.px(140.f);}
    int top()const{return tokens.px(32.f);}
    int rowH()const{return tokens.px(30.f);}
    int colWidth()const{return colIds.empty()?1:juce::jlimit(tokens.px(70.f),tokens.px(120.f),(getWidth()-labelW())/int(colIds.size()));}
    std::vector<std::unique_ptr<ui::PillButton>> cells;
    std::vector<std::string> rowIds,colIds;
    juce::StringArray names;
    juce::String lastSignature,lastNames,modernSignature;
    mixmodel::RoutingTableModel latest;
    std::vector<Row> displayRows;
    bool modern=false;
    static constexpr const char* groups[]{"Recording Devices","Playback Devices","Applications"};
    static constexpr const char* mainBuses[]{"personal","audience"};

    juce::Rectangle<int> rect(std::string_view id) const {return mixerPageRect(id).scaled(tokens.scale,226,744);}
    juce::Rectangle<int> column(int index) const {
        return mixerPageRect("routing.column."+std::to_string(index)).scaled(tokens.scale,236,754);
    }
    struct TableHeader final : juce::Component {
        explicit TableHeader(RoutingPane& pane):owner(pane){setTitle("Routing table column headings");}
        void paint(juce::Graphics& g) override {
            const auto& t=owner.tokens;
            g.fillAll(t.raised);
            constexpr const char* labels[]{"Source / Device","Input (From)","Output \xe2\x80\x94 Personal (A)","Output \xe2\x80\x94 Audience (B)"};
            constexpr const char* icons[]{"","log-in","headphones","radio"};
            for(int i=0;i<4;++i) {
                const auto col=owner.column(i).withHeight(getHeight());
                if(i) ui::drawMixerGlyph(g,icons[i],juce::Rectangle<float>(float(col.getX()+t.px(12)),0,float(t.px(18)),float(getHeight()))
                                    .withSizeKeepingCentre(float(t.px(18)),float(t.px(18))),t.textMain);
                ui::drawHeader(g,juce::String::fromUTF8(labels[i]),col.withTrimmedLeft(t.px(i?38:16)).toFloat(),t,16,t.textMain);
            }
        }
        RoutingPane& owner;
    };
    struct TableLine final : juce::Component, juce::SettableTooltipClient {
        TableLine(RoutingPane& pane,Group category,std::optional<Row> data,bool alt)
            :owner(pane),group(category),row(std::move(data)),alternate(alt) {
            if (!row) {
                setTitle(groups[size_t(group)]);
                setComponentID("routing.group."+juce::String(int(group)));
                return;
            }
            const auto id="routing.row."+juce::String(row->rowId);
            setComponentID(id); setTitle(row->label); setTooltip(row->label);
            input.setComponentID(id+".input");
            input.setMixerText(row->inputDescription.isEmpty()?"Unassigned":row->inputDescription,{},true,true);
            addAndMakeVisible(input);
            more.setComponentID(id+".more"); more.setTooltip("More sends");
            more.setMixerStyle(true,14,"more-horizontal",18);
            more.onClick=[this]{owner.showMore(*this);};
            addChildComponent(more);
            for (size_t i=0;i<sends.size();++i) {
                auto& send=sends[i];
                send.setTitle(row->label+(i==0?" Personal send":" Audience send"));
                send.setComponentID(id+"."+mainBuses[i]);
                send.setMixerStyle(true,14);
                send.onClick=[this,i]{
                    if (!row->sourceId) return;
                    if (const auto on=owner.latest.get(*row->sourceId,mainBuses[i]); on && owner.onToggle)
                        owner.onToggle(*row->sourceId,mainBuses[i],!*on);
                };
                addAndMakeVisible(send);
            }
        }
        void paint(juce::Graphics& g) override {
            const auto& t=owner.tokens;
            if (!row) {
                g.fillAll(t.raised); g.setColour(t.edge); g.fillRect(getLocalBounds().removeFromBottom(t.px(1)));
                ui::drawHeader(g,getTitle(),getLocalBounds().withTrimmedLeft(t.px(16)).toFloat(),t,16,t.textMain);
                return;
            }
            g.fillAll(alternate?t.panel.interpolatedWith(t.raised,.35f):t.panel);
            const auto glyph=juce::Rectangle<float>(float(t.px(16)),0,float(t.px(18)),float(getHeight()));
            if (row->iconId.isNotEmpty()) ui::drawMixerGlyph(g,row->iconId,glyph.withSizeKeepingCentre(glyph.getWidth(),glyph.getWidth()),t.textMain);
            ui::drawText(g,row->label,getLocalBounds().withWidth(owner.column(0).getWidth())
                .withTrimmedLeft(t.px(43)).withTrimmedRight(t.px(40)).toFloat(),t.ui(14),t.textMain);
        }
        RoutingPane& owner;
        Group group;
        std::optional<Row> row;
        bool alternate;
        InfoBox input{"Input (From)"};
        ui::MixerPill more{"","More sends"};
        std::array<ui::MixerPill,2> sends{{{"","Personal send"},{"","Audience send"}}};
    };
    TableHeader header{*this};
    juce::Component tableContent;
    MixerListViewport table;
    std::vector<std::unique_ptr<TableLine>> tableLines;
    size_t groupCount=0;

    void rebuildTable() {
        const auto pos=table.getViewPosition();
        const auto* focused=juce::Component::getCurrentlyFocusedComponent();
        const auto focusId=focused && tableContent.isParentOf(focused)?focused->getComponentID():juce::String();
        tableLines.clear();
        groupCount=0;
        for (auto group:{Group::recording,Group::playback,Group::applications}) {
            bool first=true;
            int index=0;
            for (const auto& row:displayRows) {
                if (row.group!=group) continue;
                if (first) {
                    tableLines.push_back(std::make_unique<TableLine>(*this,group,std::nullopt,false));
                    ++groupCount;
                    first=false;
                }
                tableLines.push_back(std::make_unique<TableLine>(*this,group,row,(index++%2)!=0));
            }
        }
        for (auto& row:tableLines) tableContent.addAndMakeVisible(*row);
        setTokens(tokens);
        syncTable();
        table.setViewPosition(pos);
        if (focusId.isNotEmpty())
            for (auto& row:tableLines)
                for (auto* control:{&row->more,&row->sends[0],&row->sends[1]})
                    if (control->getComponentID()==focusId && control->isEnabled() && control->isShowing())
                        control->grabKeyboardFocus();
    }
    void layoutTable() {
        header.setBounds(rect("routing.header"));
        table.setBounds(rect("routing.body"));
        const auto sb=rect("routing.scroll").getWidth();
        table.setScrollBarThickness(sb);
        const int width=table.getWidth()-sb;
        int y=0, order=1;
        for (auto& line:tableLines) {
            const auto h=line->row?mixerPageRect("routing.row").h:mixerPageRect("routing.group").h;
            const int top=tokens.px(float(y));
            const int height=tokens.px(float(y+h))-top;
            line->setBounds(0,top,width,height);
            y+=h;
            if (!line->row) continue;
            const auto cellBounds=[&](int i){
                auto col=column(i);
                if (i==3) col.removeFromRight(sb);
                return col.withHeight(height).reduced(tokens.px(10),tokens.px(2));
            };
            const auto source=cellBounds(0);
            line->more.setBounds(source.getRight()-tokens.px(28),source.getY(),tokens.px(28),source.getHeight());
            line->more.setExplicitFocusOrder(1);
            line->input.setBounds(cellBounds(1));
            for (int i=0;i<2;++i) {
                line->sends[size_t(i)].setBounds(cellBounds(i+2));
                line->sends[size_t(i)].setExplicitFocusOrder(i+2);
            }
            line->setExplicitFocusOrder(order++);
        }
        tableContent.setSize(width,tokens.px(float(y)));
    }
    void syncTable() {
        for (auto& line:tableLines) {
            if (!line->row) continue;
            const auto& row=*line->row;
            const bool mapped=row.sourceId && std::find(latest.sources().begin(),latest.sources().end(),*row.sourceId)!=latest.sources().end();
            const bool extra=std::any_of(latest.mixes().begin(),latest.mixes().end(),[](const auto& id){return id!="personal" && id!="audience";});
            line->more.setVisible(mapped && extra);
            for(size_t i=0;i<line->sends.size();++i) {
                const auto state=mapped?latest.get(*row.sourceId,mainBuses[i]):std::nullopt;
                const auto label=state?(*state?"On":"Off"):juce::String::fromUTF8("\xe2\x80\x94");
                auto& send=line->sends[i];
                send.accent=i==0?tokens.teal:tokens.audience;
                send.setEnabled(state.has_value());
                send.setWantsKeyboardFocus(state.has_value());
                send.setMixerLabel(label);
                send.setTooltip(state?label:"Send controlled by the owning strip");
                send.setDescription(state?label:"Send controlled by the owning strip");
                send.setMode(state.value_or(false)?ui::PillButton::Mode::active:ui::PillButton::Mode::idle);
            }
        }
    }
    void showMore(TableLine& line) {
        if (!line.row || !line.row->sourceId) return;
        const auto source=*line.row->sourceId;
        juce::PopupMenu menu;
        std::vector<std::string> buses;
        for (const auto& bus:latest.mixes()) {
            if (bus=="personal" || bus=="audience") continue;
            if (const auto on=latest.get(source,bus)) {
                buses.push_back(bus);
                menu.addItem(int(buses.size()),juce::String(bus).replace("_"," "),true,*on);
            }
        }
        if (buses.empty()) return;
        juce::Component::SafePointer<RoutingPane> safe(this);
        auto focus=juce::Component::SafePointer<ui::MixerPill>(&line.more);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&line.more),[safe,focus,source,buses](int item){
            if (!safe || !focus) return;
            focus->grabKeyboardFocus();
            if (item<1 || item>int(buses.size())) return;
            const auto& bus=buses[size_t(item-1)];
            if (const auto on=safe->latest.get(source,bus); on && safe->onToggle) safe->onToggle(source,bus,!*on);
        });
    }
};

}
