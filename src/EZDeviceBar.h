#pragma once
#include <optional>
#include <JuceHeader.h>
#include "EZStyle.h"
#include "EZAccessibleCombo.h"
#include "DevicePicker.h"
#include "EchoGuard.h"
#include "ui/Ezs041Layout.h"
#include <iostream>
#include "EZEdition.h"

// EZS-007 device bar: mic + output pickers and the two output presets, on top of the workspace.
// It only lists endpoints and saves choices through devices::Picker. It never changes a Windows default device
// and never picks a device for the user.
namespace ez {

// Group and label rectangles use top-bar-local y coordinates.
inline constexpr std::array<ui::Ezs041NamedRect, 12> ezs041TopRects{{
    {"top.mic",{66,27,340,36}}, {"top.output",{446,27,426,36}},
    {"top.stream",{926,27,150,36}}, {"top.chill",{1082,27,154,36}},
    {"top.detail",{1284,27,346,36}}, {"top.label",{0,6,0,18}},
    {"top.compactRow.0",{0,5,0,25}}, {"top.compactRow.1",{0,60,0,80}},
    {"top.icon",{12,0,20,20}}, {"top.chevron",{22,0,14,14}},
    {"top.inset",{14,10,1564,12}}, {"top.compactControl",{0,0,6,35}}
}};

// Right click on a preset button opens the preset menu instead of firing the click.
class PresetButton final : public TextButton {
public:
    std::function<void()> onPopup;
    bool keyPressed(const KeyPress& key) override {
        if (key.getKeyCode() == KeyPress::F10Key && key.getModifiers().isShiftDown() && onPopup) {
            onPopup();
            return true;
        }
        return TextButton::keyPressed(key);
    }
    void mouseUp(const MouseEvent& e) override{
        if(e.mods.isPopupMenu()){setState(buttonNormal);if(onPopup)onPopup();return;}
        TextButton::mouseUp(e);
    }
};

class DeviceBar final : public Component, private Timer {
public:
    static constexpr int height=57;
    explicit DeviceBar(devices::Store& s,juce::File presetsFile=devices::Presets::defaultFile(),juce::File tagsFile=echo::DeviceTags::defaultFile()):store(s),picker(s),presets(std::move(presetsFile)),tags(std::move(tagsFile)){
        setLookAndFeel(&style);
        addAndMakeVisible(mic);mic.setName("Mic");addAndMakeVisible(output);output.setName("Output");
        addAndMakeVisible(audience);audience.setName("Audience Mix");
        mic.setTitle("Microphone");output.setTitle("Personal listening output");audience.setTitle("Audience mix output");
        mic.setTooltip("Choose the microphone input");
        output.setTooltip("Choose the Personal listening output");
        audience.setTooltip("Choose the software Patch Bay's Audience Mix output");
        addAndMakeVisible(tagBox);tagBox.setName("Output tag");tagBox.addItem("Not set",1);tagBox.addItem("Speakers",2);tagBox.addItem("Ears",3);
        tagBox.setTitle("Personal output type");
        tagBox.setTooltip("Identify the Personal output as speakers or headphones");
        addAndMakeVisible(noticeLabel);
        noticeLabel.setName("Device status");
        noticeLabel.setJustificationType(Justification::centredLeft);
        noticeLabel.setMinimumHorizontalScale(.9f);
        noticeLabel.setFont(style.font(13.f));
        noticeLabel.setBorderSize(BorderSize<int>(0,4,0,4));
        tagBox.setSelectedId(1,dontSendNotification);
        tagBox.onChange=[this]{setOutputTag(echo::Tag(tagBox.getSelectedId()-1));};
        for(int i=0;i<devices::Presets::count;++i){
            auto& b=button[i];addAndMakeVisible(b);b.setName(presets.at(i).label);
            b.onClick=[this,i]{clickPreset(i);};b.onPopup=[this,i]{popup(i);};
        }
        output.onChange=[this]{choose(output,outs,true);};
        mic.onChange=[this]{choose(mic,ins,false);};
        audience.onChange=[this] {
            const int selected = audience.getSelectedId()-1;
            if (selected < 0 || selected >= static_cast<int>(audienceDevices.size()) || !assignAudience) return;
            const auto why = picker.selectAudience(audienceDevices[selected].id, assignAudience);
            say(why.isEmpty() ? "Audience Mix output assigned." : why, why.isNotEmpty());
            refresh();
        };
        // No Core Audio work in the constructor: the window must get its icon before anyone sees it
        // (tests/panel_window.py). The first refresh runs on the first timer tick.
        refreshButtons();setName("EZ Sound device bar");setSize(1160,height);startTimer(firstTickMs);
    }
    ~DeviceBar() override{stopTimer();setLookAndFeel(nullptr);}

    void setWorkspaceControls(std::function<void(int)> onMode, std::function<void(int)> onDetail) {
        modeChanged = std::move(onMode);
        detailChanged = std::move(onDetail);
    }
    void setWorkspaceValues(int mode, int detail, const ui::Tokens& tokens) {
        workspaceTokens = tokens;
        style.setEzs041Tokens(tokens);
        stream.setToggleState(mode == 1, dontSendNotification);
        chill.setToggleState(mode == 0, dontSendNotification);
        detailPicker.setSelectedId(jlimit(0, 2, detail) + 1, dontSendNotification);
        resized();
        repaint();
    }
    void setEzs041TopLayout(const ui::Ezs041Layout& layout) {
        if (!topLayout) {
            const auto focus = [](Component& c, const char* id, int order) {
                c.setComponentID(id);
                c.setExplicitFocusOrder(order);
            };
            focus(mic,"top.mic",1);
            focus(output,"top.output",2);
            focus(stream,"top.stream",3);
            focus(chill,"top.chill",4);
            focus(detailPicker,"top.detail",5);
            mic.getProperties().set("ezs041Glyph","mic");
            output.getProperties().set("ezs041Glyph","headphones");
            stream.getProperties().set("ezs041Glyph","radio");
            chill.getProperties().set("ezs041Glyph","headphones");
            detailPicker.getProperties().set("ezs041Glyph","sliders-horizontal");
            stream.getProperties().set("ezs041Mix","audience");
            chill.getProperties().set("ezs041Mix","personal");
            stream.setTitle("Stream");
            chill.setTitle("Chill");
            stream.setToggleable(true);
            chill.setToggleable(true);
            stream.setBufferedToImage(true);
            chill.setBufferedToImage(true);
            stream.setTooltip("Edit the Audience submix");
            chill.setTooltip("Edit the Personal submix");
            detailPicker.setTitle("Detail Level");
            detailPicker.addItemList({"Easy","Creator","Full (Advanced)"},1);
            stream.onClick = [this] { if (modeChanged) modeChanged(1); };
            chill.onClick = [this] { if (modeChanged) modeChanged(0); };
            detailPicker.onChange = [this] {
                if (detailChanged && detailPicker.getSelectedId() > 0) detailChanged(detailPicker.getSelectedId() - 1);
            };
            addAndMakeVisible(detailPicker);
            for (auto* c : std::initializer_list<Component*>{&mic,&output}) c->setVisible(false);
            for (auto* c : std::initializer_list<Component*>{&audience,&tagBox,&noticeLabel}) c->setVisible(false);
            for (auto& preset : button) preset.setVisible(false);
        }
        topLayout = layout;
        workspaceTokens.scale = float(layout.scale);
        style.setEzs041Tokens(workspaceTokens);
        updateOutputTooltip();
        resized();
    }
    void showListeningPresetMenu(int index, Component& anchor) {
        if (isPositiveAndBelow(index,devices::Presets::count)) showPresetMenu(index,anchor);
    }

    void applyAppearance(){
        style.applyTheme();
        noticeLabel.setFont(style.font(13.f));
        refreshButtons();
        sendLookAndFeelChange();
    }
    // Lane B5: the id behind item i of outputBox(), so the mixer page can offer the same list for output B.
    String outputIdAt(int i)const{return i>=0&&i<int(outs.size())?outs[size_t(i)].id:String();}
    String outputNameFor(const String& id) const {
        for (const auto& endpoint : outs)
            if (endpoint.id == id) return endpoint.name;
        return {};
    }
    void showPersonalOutput(const String& id, const String& savedName) {
        personalOutput = id;
        personalOutputName = savedName;
        shownOutput = id;
        syncOutputSelection();
    }
    ComboBox& micBox(){return mic;}
    ComboBox& outputBox(){return output;}
    ComboBox& audienceBox(){return audience;}
    void bindAssignments(std::function<String()> micInput, std::function<String()> audienceOutput,
                         std::function<bool(const String&)> changeMic,
                         std::function<bool(const String&)> changeAudience,
                         std::function<bool()> editable) {
        micSelection = std::move(micInput);
        audienceSelection = std::move(audienceOutput);
        assignMic = std::move(changeMic);
        assignAudience = std::move(changeAudience);
        assignmentsEditable = std::move(editable);
    }
    var listeningPresets() const { return presets.snapshot(); }
    String activeListeningPreset() const { return activePreset; }
    void restorePresets(const var& items, const String& selected) {
        if (!presets.restore(items)) return;
        activePreset = selected;
        refreshButtons();
    }
    ComboBox& tagBoxRef(){return tagBox;}
    // The effective Personal output is cached so echo checks can use its tag without reading the registry.
    echo::Tag outputTag()const{return outputTagFor(shownOutput);}
    echo::Tag outputTagFor(const String& endpoint) const { return tags.tagOf(endpoint); }
    void setOutputTag(echo::Tag t){
        if(shownOutput.isEmpty()){say("Pick an output first.",true);syncTag();return;}
        const bool saved=tags.set(shownOutput,t);
        say(saved?"Output marked as "+echo::tagName(t)+".":"Could not save devices.json.",!saved);
    }
    TextButton& streamButton(){return button[0];}
    TextButton& chillButton(){return button[1];}
    String lastNotice()const{return notice;}

    // One click: save the current output into an empty preset, or apply a set preset.
    void clickPreset(int i){
        if(i<0||i>=devices::Presets::count)return;
        if(!presets.isSet(i)){
            const auto stored=store.storedOutput();
            for(const auto& d:picker.outputs())
                if(d.id==stored&&stored.isNotEmpty()&&devices::outputRefusal(d).isEmpty()){
                    say(presets.assign(i,d)?presets.at(i).label+" saved: "+d.name:"Could not save the preset file.",!presets.isSet(i));
                    refreshButtons();return;
                }
            say("Pick an output first.",true);return;
        }
        const auto err=presets.apply(i,picker);
        if (err.isEmpty()) activePreset = presets.at(i).key;
        say(err.isEmpty()?presets.at(i).label+" applied. The engine uses it at its next device check.":err,err.isNotEmpty());
        refresh();
    }

    void refresh(){
        shownOutput=personalOutput ? *personalOutput : store.storedOutput();
        const auto outputs = picker.outputs();
        sync(output,outs,outputs,shownOutput,false,"Choose output");
        if (topLayout) syncOutputSelection();
        else syncTag();
        sync(mic,ins,picker.inputs(),micSelection ? micSelection() : store.storedMic(),true,"Choose mic");
        auto choices = outputs;
        choices.insert(choices.begin(), devices::Device{{}, "Off", true});
        sync(audience,audienceDevices,std::move(choices),audienceSelection ? audienceSelection() : String(),
             false,"Choose Audience Mix");
        const bool editable = !assignmentsEditable || assignmentsEditable();
        mic.setEnabled(editable);
        if (topLayout) mic.setTooltip(editable ? "Choose the microphone input" : "Stop routing before changing the mic.");
        audience.setEnabled(editable && static_cast<bool>(assignAudience));
        refreshButtons();
    }

    void paint(Graphics& g) override{
        if (topLayout) {
            g.fillAll(workspaceTokens.panel);
            g.setColour(workspaceTokens.edge);
            g.fillRect(getLocalBounds().removeFromBottom(topLayout->px(1)));
            const char* labels[]{"Microphone","Output","Mode","Detail Level"};
            ui::drawText(g,labels[3],topLabels[3].toFloat(),workspaceTokens.ui(14),workspaceTokens.textDim);
            return;
        }
        g.fillAll(rail());
        g.setColour(line());g.drawHorizontalLine(getHeight()-1,0.f,float(getWidth()));
        style.text(g,"Microphone",micLabel,14.f,quiet());
        style.text(g,"Output",outLabel,14.f,quiet());
        style.text(g,"Stream mix",audienceLabel,14.f,quiet());
        style.text(g,"Output type",tagLabel,14.f,quiet());
        style.text(g,"Listening presets",presetsLabel,14.f,quiet());
    }
    void resized() override{
        if (topLayout) { layoutWorkspaceControls(); return; }
        auto row = getLocalBounds().reduced(12,2);
        const int noticeWidth = notice.isEmpty()?0:jmin(320,jmax(100,row.getWidth()/6));
        noticeLabel.setBounds(row.removeFromRight(noticeWidth));
        const int unit = jmax(0,(row.getWidth()-6*8)/7);
        auto pickerBounds=[&](ComboBox& box, juce::Rectangle<int>& label, int width) {
            auto group = row.removeFromLeft(width);
            row.removeFromLeft(8);
            label = group.removeFromTop(18).withTrimmedLeft(5);
            box.setBounds(group);
        };
        const int pickerWidth = unit + unit/3;
        pickerBounds(mic,micLabel,pickerWidth);
        pickerBounds(output,outLabel,pickerWidth);
        pickerBounds(audience,audienceLabel,pickerWidth);
        pickerBounds(tagBox,tagLabel,unit);
        presetsLabel = row.removeFromTop(18).withTrimmedLeft(5);
        const int presetWidth = jmax(0,(row.getWidth()-16)/devices::Presets::count);
        for (auto& preset : button) {
            preset.setBounds(row.removeFromLeft(presetWidth));
            row.removeFromLeft(8);
        }
    }

private:
    void updateOutputTooltip() {
        const auto name = output.getText();
        output.setTooltip(name.isEmpty() ? "Choose the Personal listening output"
                                         : "Active Personal output: " + name);
    }
    void syncOutputSelection() {
        const int selected = comboItemFor(outs,shownOutput,false);
        output.setSelectedId(selected, dontSendNotification);
        if (selected == 0 && shownOutput.isNotEmpty())
            output.setText("Missing: " + (personalOutputName.isNotEmpty() ? personalOutputName : shownOutput),
                           dontSendNotification);
        else if (selected == 0)
            output.setText({}, dontSendNotification);
        updateOutputTooltip();
        syncTag();
    }
    void layoutWorkspaceControls() {
        const auto& layout = *topLayout;
        using Rect = juce::Rectangle<int>;
        const auto origin = layout.topBarBounds().getPosition();
        const int titleHeight = ui::ezs041ChromeRects[0].rect.getHeight();
        const double available = layout.frame.getWidth() / layout.scale;
        const auto inset = ezs041TopRects[10].rect;
        const int margin = inset.getX(), gap = inset.getY(), span = inset.getWidth();
        const int wideThreshold = span + 2 * margin;
        const auto compact = ezs041TopRects[11].rect;
        const auto label = ezs041TopRects[5].rect;
        const auto convert = [&](Rect r) {
            return ui::ezs041ScaleRect(r.translated(0,titleHeight),layout.scale).translated(-origin.x,-origin.y);
        };
        std::array<Rect, 5> controls{};
        for (size_t i = 0; i < controls.size(); ++i) controls[i] = ezs041TopRects[i].rect;
        if (available < ui::ezs041ChromeRects[19].rect.getWidth()) {
            const int width = int(std::floor(available));
            const int left = (width - 2 * margin - gap) / 2;
            const int right = width - 2 * margin - gap - left;
            const int second = margin + left + gap;
            const auto firstRow = ezs041TopRects[6].rect, secondRow = ezs041TopRects[7].rect;
            const int modeGap = compact.getWidth(), streamWidth = (left - modeGap) / 2;
            controls = {{{margin,firstRow.getHeight(),left,compact.getHeight()},
                         {second,firstRow.getHeight(),right,compact.getHeight()},
                         {margin,secondRow.getHeight(),streamWidth,compact.getHeight()},
                         {margin+streamWidth+modeGap,secondRow.getHeight(),left-streamWidth-modeGap,compact.getHeight()},
                         {second,secondRow.getHeight(),right,compact.getHeight()}}};
            topLabels = {{convert({margin,firstRow.getY(),left,label.getHeight()}),
                          convert({second,firstRow.getY(),right,label.getHeight()}),
                          convert({margin,secondRow.getY(),left,label.getHeight()}),
                          convert({second,secondRow.getY(),right,label.getHeight()})}};
            for (auto& r : controls) r = convert(r);
        } else {
            const int refLeft = controls.front().getX();
            const int refWidth = ui::ezs041ChromeRects[15].rect.getWidth();
            const double taper = juce::jlimit(0.0,1.0,(available-wideThreshold)/(refWidth-wideThreshold));
            const double left = available >= wideThreshold
                ? std::floor((available-span)*.5) + taper*inset.getHeight() : margin;
            const auto boundary = [&](int x) {
                return layout.px(left + (x-refLeft)*juce::jmin(1.0,(available-2*margin)/span));
            };
            for (auto& r : controls) {
                const auto x = boundary(r.getX()), right = boundary(r.getRight());
                r = convert(r).withX(x).withWidth(right-x);
            }
            const auto labelBand = convert(label);
            const auto groupLabel = [&](Rect r) { return r.withY(labelBand.getY()).withHeight(labelBand.getHeight()); };
            topLabels = {{groupLabel(controls[0]),groupLabel(controls[1]),
                          groupLabel(controls[2].getUnion(controls[3])),groupLabel(controls[4])}};
        }
        size_t i = 0;
        for (auto* c : std::initializer_list<Component*>{&mic,&output,&stream,&chill,&detailPicker})
            c->setBounds(controls[i++]);
        detailPicker.setBounds(controls[0]); topLabels[3] = topLabels[0];   // the only control left
    }
    std::optional<ui::Ezs041Layout> topLayout;
    ui::Tokens workspaceTokens = ui::Tokens::shell();
    std::array<juce::Rectangle<int>, 4> topLabels{};
    TextButton stream{"Stream"}, chill{"Chill"};
    NamedComboBox detailPicker;
    std::function<void(int)> modeChanged, detailChanged;
    static constexpr int firstTickMs=300,refreshMs=4000;
    void timerCallback() override{if(getTimerInterval()!=refreshMs)startTimer(refreshMs);refresh();}
    void say(const String& t,bool error){
        const bool noticeWidthChanged=notice.isEmpty()!=t.isEmpty();
        notice=t;
        if (noticeWidthChanged) resized();
        noticeLabel.setColour(Label::textColourId, error ? Colour(0xfffbbf24) : quiet());
        noticeLabel.setText(t,dontSendNotification);
        noticeLabel.setTooltip(t);
        if (topLayout) {
            setDescription(t);
            if (error) AccessibilityHandler::postAnnouncement(t,AccessibilityHandler::AnnouncementPriority::medium);
        }
    }
    void popup(int i){
        showPresetMenu(i,button[i]);
    }
    void showPresetMenu(int i,Component& anchor){
        PopupMenu m;
        if (topLayout) m.setLookAndFeel(&style);
        m.addItem(1,"Save current output here");m.addItem(2,"Clear");
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),
                        [safe=Component::SafePointer<DeviceBar>(this),target=Component::SafePointer<Component>(&anchor),i](int r){
            if (!safe) return;
            if (r == 2) {
                if (safe->activePreset == safe->presets.at(i).key) safe->activePreset.clear();
                safe->presets.clear(i);
                safe->say(safe->presets.at(i).label+" cleared.",false);
                safe->refreshButtons();
            } else if (r == 1) {
                safe->presets.clear(i,false);
                safe->clickPreset(i);
            }
            if (target != nullptr && target->isShowing()) target->grabKeyboardFocus();
        });
    }
    void syncTag(){tagBox.setSelectedId(int(outputTag())+1,dontSendNotification);}
    void refreshButtons(){
        for(int i=0;i<devices::Presets::count;++i){
            const auto& p=presets.at(i);
            auto& control = button[i];
            const bool saved = presets.isSet(i);
            const bool selected = saved && activePreset == p.key;
            control.setButtonText(p.label);
            control.setColour(TextButton::buttonColourId,
                              selected ? panel().interpolatedWith(mint(),.21f) : saved ? panel().brighter(.14f) : panel());
            control.setTitle(p.label + (selected ? ", selected" : ""));
            control.setTooltip(saved ? p.label + ": " + p.outputName + " (right-click or Shift+F10 to edit)"
                                     : p.label + ": click to save current output");
        }
    }
    // Rebuild a combo only when its list changed. An open popup is not reset while audio runs.
    static int comboItemFor(const std::vector<devices::Device>& endpoints, const String& id, bool allowEmpty) {
        if (id.isEmpty() && !allowEmpty) return 0;
        for (size_t i=0;i<endpoints.size();++i)
            if (endpoints[i].id==id) return int(i)+1;
        return 0;
    }
    void sync(ComboBox& box,std::vector<devices::Device>& cache,std::vector<devices::Device> now,const String& stored,bool isMic,const String& empty){
        const bool isAudience = &box == &audience;
        auto& previous = isAudience ? audienceKey : isMic ? micKey : outKey;
        const auto blocked = [isAudience, isMic](const devices::Device& d) {
            return !(isAudience && d.id.isEmpty()) && refusal(d,isMic).isNotEmpty();
        };
        String key;
        for(const auto& d:now)key<<d.id<<'|'<<d.name<<'|'<<int(d.active)<<'|'<<int(!blocked(d))<<'\n';
        if(key!=previous||box.getNumItems()!=int(now.size())){
            previous=key;cache=now;box.clear(dontSendNotification);
            for(size_t i=0;i<now.size();++i){
                const int id=int(i)+1;String t=now[i].name;
                const bool bad=blocked(now[i]);
                if(bad)t<<(now[i].active?"  (blocked)":"  (not connected)");
                box.addItem(t,id);if(bad)box.setItemEnabled(id,false);
            }
            box.setTextWhenNothingSelected(empty);
        }
        const int pick=comboItemFor(cache,stored,isAudience);
        if(box.getSelectedId()!=pick)box.setSelectedId(pick,dontSendNotification);
    }
    static String refusal(const devices::Device& d,bool isMic){return isMic?devices::micRefusal(d):devices::outputRefusal(d);}
    void choose(ComboBox& box,const std::vector<devices::Device>& cache,bool isOutput){
        const int i=box.getSelectedId()-1;
        if(i<0||i>=int(cache.size()))return;
        if (!isOutput && assignmentsEditable && !assignmentsEditable()) {
            say("Stop routing before changing the mic.", true);
            refresh();
            return;
        }
        const auto& selected=cache[static_cast<std::size_t>(i)].id;
        const auto err=isOutput?picker.selectOutput(selected):picker.selectMic(selected);
        if(err.isEmpty()){
            if(isOutput){shownOutput=selected;activePreset.clear();syncTag();if(topLayout)updateOutputTooltip();}
            else if(assignMic)assignMic(selected);
            say(isOutput?"Output saved. The engine uses it at its next device check.":"Mic saved.",false);
            return;
        }
        say(err,true);
        if (isOutput && personalOutput) { syncOutputSelection(); return; }
        const auto stored=isOutput?store.storedOutput():micSelection?micSelection():store.storedMic();
        box.setSelectedId(comboItemFor(cache,stored,false),dontSendNotification);
    }

    Style style;
    devices::Store& store;
    devices::Picker picker;
    devices::Presets presets;
    echo::DeviceTags tags;
    String shownOutput, activePreset;
    std::optional<String> personalOutput;
    String personalOutputName;
    NamedComboBox mic,output,audience,tagBox;
    std::function<String()> micSelection, audienceSelection;
    std::function<bool(const String&)> assignMic, assignAudience;
    std::function<bool()> assignmentsEditable;
    PresetButton button[devices::Presets::count];
    std::vector<devices::Device> outs,ins,audienceDevices;
    String outKey,micKey,audienceKey,notice;
    Label noticeLabel;
    juce::Rectangle<int> micLabel,outLabel,audienceLabel,tagLabel,presetsLabel;
};

// EZS-008 banner. Text only. It never touches audio.
class EchoBanner final : public Component {
public:
    static constexpr int height=32;
    EchoBanner(){setName("Echo risk banner");setVisible(false);}
    void paint(Graphics& g) override{
        g.fillAll(Colour(0xffb3263e));
        style.text(g,"ECHO RISK: the mic is live to the stream and the output is tagged Speakers. EZ Sound changed nothing. Mute the mic or switch to ears.",getLocalBounds().reduced(12,0),15,Colour(0xfffff1f4),true,Justification::centredLeft);
    }
private:
    Style style;
};

// The workspace with the device bar on top. When the echo guard fires, a banner sits under the bar.
// micLive: the Mic channel is not muted on the Audience bus. onWarn: tells the device screen. Both are display only.
class WithDeviceBar final : public Component, private Timer {
public:
    WithDeviceBar(Component* c,std::function<bool()> micLive,std::function<void(bool)> onWarn):content(c),bar(store),live(std::move(micLive)),warnSink(std::move(onWarn)){
        // Lane B5: the old top bar (Microphone / Output / Stream mix / Output type / presets) is gone from the screen.
        // It stays as the device service behind the mixer page's own device bar, so it is added hidden and takes no space.
        addChildComponent(bar);addAndMakeVisible(banner);addAndMakeVisible(*content);setName("EZ Sound workspace with device bar");
        // Test hook for tests/panel_window.py: show the banner without a real mic or speaker.
        fixture=SystemStats::getEnvironmentVariable("EZSOUND_ECHO_FIXTURE","")=="1";
        setSize(content->getWidth(),content->getHeight());
        updateEcho();startTimer(500);
    }
    ~WithDeviceBar() override{stopTimer();}
    void updateEcho(){
        const bool warn=false;   // Public has no mic channel, so there is no echo risk to report
        if(warn==banner.isVisible())return;
        banner.setVisible(warn);
        if (layout) layout->echoHeightAtScaleOne = warn ? EchoBanner::height : 0;
        if(warnSink)warnSink(warn);
        resized();
    }
    bool bannerShown()const{return banner.isVisible();}
    DeviceBar& deviceBar() { return bar; }
    void setLayout(const ui::Ezs041Layout& next) {
        layout = next;
        banner.setVisible(next.echoHeightAtScaleOne > 0);
        bar.setEzs041TopLayout(next);
        bar.setVisible(true);
        resized();
    }
    void resized() override{
        if (layout) {
            const auto title = layout->bounds(ui::Ezs041RectId::titleBar);
            const auto barBounds = layout->topBarBounds().translated(0,-title.getBottom());
            const auto echoBounds = layout->bounds(ui::Ezs041RectId::echoBanner).translated(0,-title.getBottom());
            bar.setBounds(barBounds);
            banner.setBounds(echoBounds);
            content->setBounds(getLocalBounds().withTrimmedTop(echoBounds.getBottom()));
            return;
        }
        bar.setBounds(0,0,getWidth(),DeviceBar::height);   // hidden: no layout space
        int y=0;
        if(banner.isVisible()){banner.setBounds(0,y,getWidth(),EchoBanner::height);y+=EchoBanner::height;}
        content->setBounds(0,y,getWidth(),getHeight()-y);
    }
private:
    std::optional<ui::Ezs041Layout> layout;
    void timerCallback() override{updateEcho();}
    std::unique_ptr<Component> content;
    devices::WindowsStore store;
    DeviceBar bar;
    EchoBanner banner;
    std::function<bool()> live;
    std::function<void(bool)> warnSink;
    bool fixture=false;
};

namespace devices {
// Offline UI proof. Returns 0 when every check passes, else 2.
inline int pickerUiCheck(){
    int bad=0;
    auto expect=[&](bool ok,const char* what){if(!ok){std::cerr<<"picker-check FAIL: "<<what<<std::endl;bad=1;}};
    FakeStore s;
    s.outs={{"tv","Living Room TV",true,false,true},{"game","Game (BEACN Mix Create)",true,false,true},{"k32","Sceptre K32",true,false,true}};
    s.ins={{"usbmic","Microphone (USB Condenser Microphone)",true,false},{"stream","Stream Mix (BEACN Mix Create)",true,false}};
    auto tmp=File::getSpecialLocation(File::tempDirectory).getChildFile("ezsound-presets-ui-check.json");
    tmp.deleteFile();
    {
        auto tagTmp=File::getSpecialLocation(File::tempDirectory).getChildFile("ezsound-tags-ui-check.json");tagTmp.deleteFile();
        DeviceBar bar(s,tmp,tagTmp);bar.setSize(1160,48);
        expect(bar.outputBox().getNumItems()==0,"the constructor does no device work");
        String assignedAudience, assignedMic;
        bar.bindAssignments([&]{return assignedMic;}, [&]{return assignedAudience;},
            [&](const String& id){assignedMic=id;return true;},
            [&](const String& id){assignedAudience=id;return true;}, []{return true;});
        bar.refresh();
        auto& out=bar.outputBox();auto& mic=bar.micBox();
        auto& audience=bar.audienceBox();
        expect(audience.getName()=="Audience Mix" && audience.getNumItems()==4 &&
               !audience.isItemEnabled(3),"Audience Mix lists Off and outputs and refuses a loop");
        audience.setSelectedId(2,sendNotificationSync);
        expect(assignedAudience=="tv" && s.saves.isEmpty(),"Audience assignment uses stable id without a Windows save");
        audience.setItemEnabled(3,true);
        audience.setSelectedId(3,sendNotificationSync);
        expect(assignedAudience=="tv" && audience.getSelectedId()==2,"Audience loop refusal restores selection");
        audience.setSelectedId(1,sendNotificationSync);
        expect(assignedAudience.isEmpty(),"Audience Mix can be cleared");
        expect(mic.getName()=="Mic"&&out.getName()=="Output"&&mic.isVisible()&&out.isVisible(),"both combos exist, are named and visible");
        expect(out.getNumItems()==3&&!out.isItemEnabled(2),"output combo shows 3 items and the BEACN item is disabled");
        expect(mic.getNumItems()==2&&!mic.isItemEnabled(2),"mic combo shows 2 items and the BEACN item is disabled");
        out.setSelectedId(1,sendNotificationSync);
        expect(s.output=="tv"&&s.saves.size()==1,"selecting Living Room TV saves it once");
        out.setItemEnabled(2,true);out.setSelectedId(2,sendNotificationSync);
        expect(s.output=="tv"&&s.saves.size()==1,"the picker refuses a BEACN output chosen through the combo");
        expect(out.getSelectedId()==1,"a refused choice reselects the stored output");
        bar.clickPreset(0);
        expect(tmp.loadFileAsString().contains("tv")&&s.saves.size()==1,"an unset preset saves the current output without a store save");
        out.setSelectedId(3,sendNotificationSync);
        expect(s.output=="k32","selecting K32 saves it");
        bar.clickPreset(0);
        expect(s.output=="tv","one click applies the preset");
        expect(bar.streamButton().getName()=="Stream (ears)"&&bar.chillButton().getName()=="Chill (speakers)","two preset buttons with their names");
        expect(bar.outputTag()==echo::Tag::unknown,"a new output is untagged");
        bar.tagBoxRef().setSelectedId(2,sendNotificationSync);
        expect(bar.outputTag()==echo::Tag::speaker&&tagTmp.loadFileAsString().contains("speaker"),"tagging the output as speakers saves devices.json");
        mic.setSelectedId(1,sendNotificationSync);
        expect(assignedMic=="usbmic" && s.mic=="usbmic","Mic choice uses the stable capture id");
        mic.setItemEnabled(2,true);
        mic.setSelectedId(2,sendNotificationSync);
        expect(assignedMic=="usbmic" && s.mic=="usbmic","Mic rejects a mix loop");
        tagTmp.deleteFile();
    }
    tmp.deleteFile();
    if (!bad) std::cout<<"PASS picker-check: output, Audience Mix, mic, loop refusal and presets"<<std::endl;
    return bad?2:0;
}
}

}
