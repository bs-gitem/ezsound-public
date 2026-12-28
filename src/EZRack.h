#pragma once
#include <JuceHeader.h>
#include "ChannelLabels.h"
#include "MuteModel.h"
#include "mix/SessionChannelVolume.h"
#include "EZStyle.h"
#include "EZTheme.h"
#include "mixmodel/ListeningDeviceModel.h"
#include "ui/All.h"

// EZS-006 / EZS-027 / lane B5: the mixer strips. A strip is a VIEW. It keeps no mixer state of its own.
// The console owns levels[][], muted[][], routes[][] and linked[]. It pushes them in with show().
// The strip reports user input through the callbacks. ALL drawing comes from src/ui (ChannelStrip, ListeningStrip):
// there is no second drawing system here. This file only maps console data onto those parts.
namespace ez {

// The current look as library tokens (themedTokens), with Liquid Glass applied.
inline ui::Tokens currentTokens() {
    auto tokens=themedTokens();
    tokens.reducedMotion=!controlMotion;
    if (liquidGlass) {
        tokens.panel=tokens.panel.interpolatedWith(tokens.textMain,.12f);
        tokens.raised=tokens.raised.interpolatedWith(tokens.textMain,.12f);
        // The strips are tinted surfaces, so glass lifts them too, as far as their text stays readable.
        const auto lift=[&](juce::Colour& colour,juce::Colour text) {
            for (float amount=.12f;amount>0.f;amount-=.01f) {
                const auto mixed=colour.interpolatedWith(tokens.textMain,amount);
                if (ui::contrastRatio(text,mixed)>=4.5) {colour=mixed;return;}
            }
        };
        for (auto& channel : tokens.channels) {
            lift(channel.face,tokens.textDim);
            lift(channel.header,tokens.textMain);
            lift(channel.well,tokens.textDim);
        }
    }
    return tokens;
}

// Redraw gate for a meter. A strip repaints only when the number of lit segments changes (EZS meter-repaint baseline).
struct MeterGate {
    static constexpr int segments=16;
    float left=0, right=0;
    bool stereo=false;
    static int litSegments(float level) {
        return int(std::ceil(juce::jlimit(0.f,1.f,level)*float(segments)));
    }
    bool setReadings(float nextLeft,float nextRight,bool nextStereo) {
        nextLeft=juce::jlimit(0.f,1.f,nextLeft);
        nextRight=juce::jlimit(0.f,1.f,nextRight);
        const bool needsPaint=stereo!=nextStereo || litSegments(left)!=litSegments(nextLeft) ||
            (nextStereo && litSegments(right)!=litSegments(nextRight));
        left=nextLeft;
        right=nextRight;
        stereo=nextStereo;
        return needsPaint;
    }
};

// A 0..100 view of a ui::Fader (the console and its checks think in whole percent).
struct PercentFader {
    ui::Fader& fader;
    double getValue() const { return double(juce::roundToInt(fader.getValue()*100.f)); }
    void setValue(double percent,juce::NotificationType notify=juce::dontSendNotification) {
        fader.setValue(float(percent/100.0),notify!=juce::dontSendNotification);
    }
    bool keyPressed(const juce::KeyPress& key) { return fader.keyPressed(key); }
    bool isVisible() const { return fader.isVisible(); }
};

// A press target with no drawing. The hardware knob press and the Stream button press land here too.
struct PressAction {
    std::function<void()> onClick;
    juce::String text;
    juce::String getButtonText() const { return text; }
};

class RackChannel final : public juce::Component
    , public juce::DragAndDropTarget
{
public:
    struct View {
        int personal=100,audience=100;          // send levels 0..100
        bool linked=false;
        int mutedBuses=0;                       // Personal, Audience and Voice Chat bits
        std::vector<juce::String> apps;         // apps on the channel
        int knobAction=0,buttonAction=1;         // MuteModel::Action values for the two drop-downs
        juce::Image icon;                       // cached app exe icon (app UI only)
    };
    enum Bus { personalBus=0, audienceBus=1 };

    std::function<void(int bus,int level)> setGain;  // bus 0 = Personal, 1 = Audience
    std::function<void(bool on)> setLink;
    std::function<void()> pressKnobMute,pressFlatMute;
    std::function<void(int bus)> muteBus;            // round icon buttons: mute one send
    std::function<void(bool knob,int action)> setAction; // the two drop-downs
    std::function<void(int)> move;                   // controller page order: -1 earlier, +1 later (keyed by channel ID)
    std::function<void(int)> moveView;               // screen order only: -1 left, +1 right
    std::function<void()> editEq;
    std::function<void(bool)> setLocked;

    // id picks the header icon. barColour only picks the colour bar of the legacy header.
    RackChannel(const juce::String& label,const juce::String& id,int barColour=0)
        : channelId(id), strip(label,juce::jlimit(0,3,barColour%4)) {
        addAndMakeVisible(strip);
        strip.setChannel(channelColour(id));
        strip.getPersonalFader().setComponentID("public-"+channelId+"-level");
        strip.getPersonalSend().setComponentID("public-"+channelId+"-mute");
        knobPress.onClick=[this]{if(pressKnobMute)pressKnobMute();};
        flatPress.onClick=[this]{if(pressFlatMute)pressFlatMute();};
        earlierAction.onClick=[this]{if(move)move(-1);};
        laterAction.onClick=[this]{if(move)move(1);};
        // The strip's own link button toggles itself. Ours also tells the console.
        strip.getLink().onClick=[this]{
            strip.setLinked(strip.getLink().getToggleState());
            if(setLink)setLink(strip.getLink().getToggleState());
        };
        strip.getPersonalFader().onValueChange=[this](float v){if(setGain)setGain(personalBus,juce::roundToInt(v*100.f));};
        strip.getAudienceFader().onValueChange=[this](float v){if(setGain)setGain(audienceBus,juce::roundToInt(v*100.f));};
        strip.getPersonalSend().onClick=[this]{if(muteBus)muteBus(personalBus);};
        strip.getAudienceSend().onClick=[this]{if(muteBus)muteBus(audienceBus);};
        strip.getHeader().onMenu=[this]{showHeaderMenu();};
        strip.getHeader().onLockChange=[this](bool on){applyLock(on);if(setLocked)setLocked(on);};
        strip.getHeader().onReorder=[this](int steps){
            const int direction=steps<0?-1:1;
            for (int i=0;i<std::abs(steps);++i) if(moveView)moveView(direction);
        };
        for (int i=0;i<3;++i) {
            strip.getKnobDrop().addItem("Knob: "+actionName(i),i+1);
            strip.getButtonDrop().addItem(actionName(i),i+1);
        }
        strip.getKnobDrop().onChange=[this]{if(setAction&&strip.getKnobDrop().getSelectedId()>0)setAction(true,strip.getKnobDrop().getSelectedId()-1);};
        strip.getButtonDrop().onChange=[this]{if(setAction&&strip.getButtonDrop().getSelectedId()>0)setAction(false,strip.getButtonDrop().getSelectedId()-1);};
        strip.getKnobDrop().setSelectedId(1,juce::dontSendNotification);
        strip.getButtonDrop().setSelectedId(2,juce::dontSendNotification);
        applyAppearance();
        setLabel(label);
    }

    void setLabel(const juce::String& label){
        title=label;
        strip.getHeader().setName(label);
        strip.getPersonalFader().setTitle(label+" level");
        strip.getPersonalSend().setChannel(label);
        strip.getSources().setTitle("Apps in "+label);
        setTitle(label+" channel");
        refreshMuteState();
        repaint();
    }
    // A hidden channel is not drawn. The console's "+" tab reveals it.
    void setSpare(bool isSpare){spare=isSpare;}
    bool isSpare()const{return spare;}
    // Workspace modes above Easy add the Source EQ item to the header menu.
    void setStripToolsVisible(bool visible){
        showStripTools=visible;
        if (strip.usesEzs041Layout()) {
            strip.getKnobDrop().setVisible(visible);
            strip.getButtonDrop().setVisible(visible);
        }
    }
    bool eqAvailable()const{return showStripTools && !spare;}

    // Push mixer data in. No notification: this is a view refresh, not a user change.
    void show(const View& v){
        strip.getPersonalFader().setValue(float(v.personal)/100.f,false);
        strip.getAudienceFader().setValue(float(v.audience)/100.f,false);
        strip.setLinked(v.linked);
        if (mutedBuses!=v.mutedBuses || knobActionIndex!=v.knobAction || buttonActionIndex!=v.buttonAction) {
            mutedBuses=v.mutedBuses;
            knobActionIndex=v.knobAction;
            buttonActionIndex=v.buttonAction;
            refreshMuteState();
        }
        juce::StringArray names;
        juce::String joined;
        for(auto& a:v.apps){names.add(a);joined<<a<<"\n";}
        appsShown=joined;
        strip.setSources(names);
        icon=v.icon;
        repaint();
    }
    void applyAppearance() {
        setMixerTokens(currentTokens());
        repaint();
    }
    void setMixerTokens(const ui::Tokens& tokens) {
        strip.setTokens(tokens);
        if (strip.usesEzs041Layout()) {
            strip.getPersonalFader().setCharacter(controlCharacters);
            strip.getAudienceFader().setCharacter(controlCharacters);
        }
    }
    void setEzs041Layout(bool use = true) {
        strip.getHeader().setChannelIcon(ChannelLabels::headerIcon(channelId));
        strip.setEzs041Layout(use);
        if (!use) {
            strip.getKnobDrop().setVisible(true); strip.getButtonDrop().setVisible(true);
            strip.getPersonalFader().setCharacter(false); strip.getAudienceFader().setCharacter(false);
        }
        setStripToolsVisible(showStripTools);
        setMixerTokens(strip.tokens);
    }
    // Locked = the faders refuse input (the lock icon under the header).
    void lockStrip(bool on){strip.getHeader().setLocked(on);applyLock(on);}
    bool isLocked()const{return const_cast<ui::ChannelStrip&>(strip).getHeader().isLocked();}

    bool hasIcon()const{return icon.isValid();}
    void setMeter(float left, float right=0.f, bool stereo=false) {
        if (!gate.setReadings(left,right,stereo)) return;
        for (auto* fader : {&strip.getPersonalFader(),&strip.getAudienceFader()})
            fader->getMeter().setLevels(gate.left,gate.left,stereo?gate.right:-1.f,stereo?gate.right:-1.f);
    }
    void setMeterVisuals(const ui::MeterVisual& personal,const ui::MeterVisual& audience) {
        for (int bus=0;bus<2;++bus) {
            auto visual=bus==0?personal:audience;
            const int muteBit=bus==0?MuteModel::personal:MuteModel::audience;
            if (mutedBuses & (1<<muteBit)) visual={{},ui::MeterVisualState::muted,{}};
            (bus==0?personalUi():audienceUi()).getMeter().setVisual(visual);
        }
    }
    static bool checkMeterPaint() {
        MeterGate sample;
        if (!sample.setReadings(.031f,0.f,false) ||
            sample.setReadings(.060f,0.f,false) || sample.left!=.060f ||
            !sample.setReadings(.063f,0.f,false) ||
            !sample.setReadings(.063f,.01f,true) ||
            sample.setReadings(.063f,.02f,true) || sample.right!=.02f ||
            !sample.setReadings(.063f,.13f,true) ||
            !sample.setReadings(0.f,0.f,false)) return false;
        int priorRedraws=0,segmentRedraws=0;
        float prior=0.f;
        for (int tick=1;tick<=200;++tick) {
            const float reading=float(tick)/200.f;
            if (std::abs(reading-prior)>.004f) {
                ++priorRedraws;
                prior=reading;
            }
            if (sample.setReadings(reading,0.f,false)) ++segmentRedraws;
        }
        std::printf("meter redraw requests for 200 rising readings: prior=%d segment-based=%d\n",
                    priorRedraws,segmentRedraws);
        return MeterGate::litSegments(0.f)==0 && MeterGate::litSegments(1.f)==16 &&
            priorRedraws==200 && segmentRedraws==16 && sample.left==1.f;
    }

    // Names are read by tests through the strip parts.
    PercentFader personalFader(){return {strip.getPersonalFader()};}
    PercentFader audienceFader(){return {strip.getAudienceFader()};}
    float meterLevel()const{return juce::jmax(gate.left,gate.right);}
    juce::String appsText()const{return appsShown;}
    juce::String muteStatus()const{return status;}
    juce::Button& linkButton(){return strip.getLink();}
    PressAction& knobMuteButton(){return knobPress;}
    PressAction& flatMuteButton(){return flatPress;}
    juce::Button& personalMuteButton(){return strip.getPersonalSend();}
    juce::String drawnTitle() const {return title;} // the strip header draws it
    std::function<bool(const juce::var&)> acceptsApp;
    std::function<void(const juce::var&)> onAppDrop;
    bool isInterestedInDragSource(const SourceDetails& source) override {
        return acceptsApp && acceptsApp(source.description);
    }
    void itemDragEnter(const SourceDetails&) override { dropHighlighted=true; repaint(); }
    void itemDragExit(const SourceDetails&) override { dropHighlighted=false; repaint(); }
    void itemDropped(const SourceDetails& source) override {
        itemDragExit(source);
        if (onAppDrop) onAppDrop(source.description);
    }
private:
    bool dropHighlighted{};
public:
    juce::Button& audienceMuteButton(){return strip.getAudienceSend();}
    PressAction& earlierButton(){return earlierAction;}
    PressAction& laterButton(){return laterAction;}
    juce::Component& headerComponent(){return strip.getHeader();}
    juce::ComboBox& knobDropDown(){return strip.getKnobDrop();}
    juce::ComboBox& buttonDropDown(){return strip.getButtonDrop();}
    ui::SendButton& personalSend(){return strip.getPersonalSend();}
    ui::SendButton& audienceSend(){return strip.getAudienceSend();}
    ui::StripHeader& header(){return strip.getHeader();}
    ui::Fader& personalUi(){return strip.getPersonalFader();}
    ui::Fader& audienceUi(){return strip.getAudienceFader();}
    juce::String knobCaption()const{return "Knob: "+actionName(knobActionIndex);}
    juce::String flatCaption()const{return actionName(buttonActionIndex);}
    static constexpr int minimumHeight=534;

    void paintOverChildren(juce::Graphics& g) override {
        if (dropHighlighted) {
            const auto& colours=strip.tokens.channel(channelColour(channelId));
            g.setColour(colours.line);
            g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(2.f), 8.f, 3.f);
        }
        if (strip.usesEzs041Layout()) return;
        const auto tokens=currentTokens();
        if (icon.isValid())   // cached exe icon, top right of the source list
            g.drawImageWithin(icon,getWidth()-30,tokens.px(380.f),16,16,juce::RectanglePlacement::centred);
        if (mutedBuses==MuteModel::everywhereMask) {   // "/ MUTED" tag: red is never the only signal
            const auto tag=juce::Rectangle<float>(float(getWidth()-78)*.5f,float(tokens.px(356.f)),78.f,16.f);
            ui::strokeRound(g,tag,8.f,tokens.red,1.5f);
            ui::drawText(g,"/ MUTED",tag,tokens.bold(tokens.fontSmall-1.f),tokens.red,juce::Justification::centred);
        } else if (mutedBuses) {
            g.setColour(juce::Colour(themeWarning));
            g.fillRect(3.f,8.f,2.f,20.f);
        }
    }
    void resized() override { strip.setBounds(getLocalBounds()); }

private:
    // Strip position colours of the five session channels. Personal's Mic takes System's and External takes Browser's.
    static ui::Channel channelColour(const juce::String& id){
        const auto index=ezmix::sessionChannelIndex(id.toStdString());
        if (index) return ui::Channel(int(*index));
        return id=="mic" ? ui::Channel::system : ui::Channel::browser;
    }
    static juce::String actionName(int action){
        static const char* names[]{"Mute to All","Mute to Audience","Mute to Personal"};
        return names[juce::jlimit(0,2,action)];
    }
    void applyLock(bool on){
        strip.getPersonalFader().setEnabled(!on);
        strip.getAudienceFader().setEnabled(!on);
        strip.getPersonalFader().repaint();strip.getAudienceFader().repaint();
    }
    // Every fader cap is the same vector cap (ui::paintCap). The 8-bit character lives in the corner slot only (EZCharacterSlot.h).
    void refreshMuteState(){
        const bool all=mutedBuses==MuteModel::everywhereMask;
        const bool stream=(mutedBuses&(1<<MuteModel::audience))!=0;
        knobPress.text=all?"Unmute":"Mute";
        flatPress.text=stream?"Unmute stream":"Stream";
        const bool personalMuted=(mutedBuses&(1<<MuteModel::personal))!=0;
        strip.getPersonalSend().setMuted(personalMuted);
        strip.getAudienceSend().setMuted(stream);
        if (strip.usesEzs041Layout()) {
            const ui::MeterVisual empty{{},ui::MeterVisualState::muted,{}};
            if (personalMuted) personalUi().getMeter().setVisual(empty);
            if (stream) audienceUi().getMeter().setVisual(empty);
        }
        strip.getKnobDrop().setSelectedId(knobActionIndex+1,juce::dontSendNotification);
        strip.getButtonDrop().setSelectedId(buttonActionIndex+1,juce::dontSendNotification);
        juce::StringArray destinations;
        if (mutedBuses&(1<<MuteModel::personal)) destinations.add("Personal");
        if (stream) destinations.add("Stream");
        if (mutedBuses&(1<<MuteModel::voiceChat)) destinations.add("Voice Chat");
        status=all?juce::String("Muted everywhere")
            : destinations.isEmpty()?juce::String("Unmuted"):destinations.joinIntoString(" + ")+" muted";
        repaint();
    }
    void showHeaderMenu(){
        juce::PopupMenu menu;
        menu.addItem(1,"Move left");
        menu.addItem(2,"Move right");
        if (eqAvailable()) menu.addItem(3,"Source EQ");
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&strip.getHeader()),
            [safe=juce::Component::SafePointer<RackChannel>(this)](int choice){
                if (!safe || choice==0) return;
                if (choice==3) {if(safe->editEq)safe->editEq();}
                else if (safe->moveView) safe->moveView(choice==1?-1:1);
            });
    }

    juce::String channelId;
    ui::ChannelStrip strip;
    MeterGate gate;
    PressAction knobPress,flatPress,earlierAction,laterAction;
    juce::String title,status="Unmuted",appsShown;
    juce::Image icon;
    int mutedBuses=0;
    int knobActionIndex=0,buttonActionIndex=1;   // 0 Mute to All, 1 Mute to Audience, 2 Mute to Personal
    bool showStripTools=false,spare=false;
};

// The first strip: Listening Device. A and B are the two Personal listening outputs.
// It shows the ListeningDeviceModel. It owns no state. Faders A and B show view levels the console keeps; they do not
// change Windows audio (lane B5 return: no engine wiring for them).
class RackListening final : public juce::Component {
public:
    std::function<void(int slot)> selectSlot;        // 0 = A, 1 = B
    std::function<void(bool)> setMuted;
    std::function<void(int slot,int percent)> setLevel;
    std::function<void(bool)> setLocked;
    std::function<void(juce::Component&)> onDeviceMenu;

    RackListening() : strip("Listening Device") {
        addAndMakeVisible(strip);
        strip.getButtonA().onClick=[this]{if(selectSlot)selectSlot(0);};
        strip.getButtonB().onClick=[this]{if(selectSlot)selectSlot(1);};
        strip.getMute().onClick=[this]{if(setMuted)setMuted(strip.getMute().getToggleState());};
        strip.getFaderA().onValueChange=[this](float v){if(setLevel)setLevel(0,juce::roundToInt(v*100.f));};
        strip.getFaderB().onValueChange=[this](float v){if(setLevel)setLevel(1,juce::roundToInt(v*100.f));};
        strip.getHeader().onLockChange=[this](bool on){
            lockStrip(on);
            if(setLocked)setLocked(on);
        };
        strip.getHeader().onMenu=[this]{showHeaderMenu();};
        setTitle("Listening Device strip");
        applyAppearance();
    }
    // `unavailableReason` is empty when the running listening engine can mute. Otherwise the button is disabled and says why.
    void show(const mixmodel::ListeningDeviceModel& model,int levelA,int levelB,const juce::String& unavailableReason={}){
        using Slot=mixmodel::ListeningDeviceModel::Slot;
        const auto active=model.activeSlot();
        if (strip.usesEzs041Layout() && !active) strip.setSelection({});
        else strip.setActive(model.isActive(Slot::B)?ui::ListeningStrip::Active::b:ui::ListeningStrip::Active::a);
        for (auto slot : {Slot::A,Slot::B}) {
            auto& button=slot==Slot::A?strip.getButtonA():strip.getButtonB();
            const auto label=juce::String(std::string(model.device(slot).label()));
            button.setTooltip(label);
            button.setDescription(label);
        }
        strip.setMuted(model.muted);   // always show the applied model state, never the last click
        listeningMuted=model.muted;
        if (listeningMuted && strip.usesEzs041Layout()) setMeterVisuals({},{});
        const bool canMute=unavailableReason.isEmpty();
        strip.getMute().setEnabled(canMute);
        strip.getMute().setTooltip(unavailableReason);
        strip.getMute().setTitle(canMute?juce::String(model.muted?"Unmute listening":"Mute listening"):unavailableReason);
        strip.getFaderA().setValue(float(levelA)/100.f,false);
        strip.getFaderB().setValue(float(levelB)/100.f,false);
        juce::StringArray lines;
        for (auto slot : {Slot::A,Slot::B})
            if (!model.device(slot).id.empty()) lines.add(juce::String((slot==Slot::A?"A  ":"B  "))+juce::String(std::string(model.device(slot).label())));
        strip.setDevices(lines);
        repaint();
    }
    void applyAppearance(){setMixerTokens(currentTokens());repaint();}
    void setMixerTokens(const ui::Tokens& tokens) {
        strip.setTokens(tokens);
        if (strip.usesEzs041Layout()) {
            faderA().setCharacter(controlCharacters); faderB().setCharacter(controlCharacters);
        }
    }
    void setEzs041Layout(bool use = true) {
        strip.setEzs041Layout(use);
        if (!use) { faderA().setCharacter(false); faderB().setCharacter(false); }
        setMixerTokens(strip.tokens);
    }
    void lockStrip(bool on) {
        header().setLocked(on);
        faderA().setEnabled(!on); faderB().setEnabled(!on);
    }
    void setMeter(float level){
        strip.getFaderA().getMeter().setLevels(level,level);
        strip.getFaderB().getMeter().setLevels(0.f,0.f);
    }
    void setMeterVisuals(const ui::MeterVisual& a,const ui::MeterVisual& b) {
        const ui::MeterVisual empty{{},ui::MeterVisualState::muted,{}};
        faderA().getMeter().setVisual(listeningMuted?empty:a);
        faderB().getMeter().setVisual(listeningMuted?empty:b);
    }
    // Test access.
    bool activeIsB(){return strip.getActive()==ui::ListeningStrip::Active::b;}
    juce::Button& buttonA(){return strip.getButtonA();}
    juce::Button& buttonB(){return strip.getButtonB();}
    juce::Button& muteButton(){return strip.getMute();}
    ui::Fader& faderA(){return strip.getFaderA();}
    ui::Fader& faderB(){return strip.getFaderB();}
    ui::StripHeader& header(){return strip.getHeader();}
    void resized() override { strip.setBounds(getLocalBounds()); }
private:
    void showHeaderMenu() {
        if (!strip.usesEzs041Layout()) return;
        juce::PopupMenu menu;
        if (onDeviceMenu) menu.addItem(1,"Listening devices");
        menu.addItem(2,header().isLocked()?"Unlock faders":"Lock faders");
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&header()),
            [safe=juce::Component::SafePointer<RackListening>(this)](int choice){
                if (!safe) return;
                if (choice==1 && safe->onDeviceMenu) safe->onDeviceMenu(safe->header());
                if (choice==2 && safe->header().onLockChange) safe->header().onLockChange(!safe->header().isLocked());
            });
    }
    ui::ListeningStrip strip;
    bool listeningMuted=false;
};
}
