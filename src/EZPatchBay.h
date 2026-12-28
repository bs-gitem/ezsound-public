#pragma once
#include "EZLiveMix.h"
#include "ChannelLabels.h"
#include "EchoGuard.h"
#include "ListeningMute.h"
#include "mix/MeterFeed.h"
#include "EZAccessibleCombo.h"
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max
#include "mix/ChannelEq.h"
#include "mic/MicChain.h"
#include "mix/MeterModel.h"
#pragma pop_macro("max")
#pragma pop_macro("min")

// Owns the live router thread separately from device discovery and the audio UI.
class EZPatchBay final : public juce::Component {
    using String=juce::String;
    ez::NamedComboBox sourceSlot,sourceDevice,busSlot,busDevice;
    juce::Label sourceLabel,busLabel,status;
    juce::TextButton power{"Start routing"};
    juce::ToggleButton processMic{"Use profile mic processing"};
    ez::NamedComboBox sidetone;
    std::atomic<float> monitorGainA{0.f},monitorGainB{0.f};
    float selectedMonitorGain=0.f;
    std::function<ez::echo::Tag(const String&)> tagFor;
    std::function<bool()> monitorBlocked;
    std::array<String,8> sourceIds{};
    std::array<String,6> destIds{};
    String personalB;
    juce::TextButton listening{"Listening A"};
    std::atomic<bool> listenB{false};
    // Owned here so it outlives every worker run. Passed to runLiveMix and read once per output block.
    ezsound::listening::PersonalOutputMute personalMute;
    void updateListening(){
        if(personalB.isEmpty() || destIds[0].isEmpty())listenB.store(false);
        listening.setEnabled(personalB.isNotEmpty() && destIds[0].isNotEmpty());
        listening.setButtonText(listenB.load()?"Listening B":"Listening A");
    }
    juce::StringArray inputs,outputs;
    juce::var lastEndpoints;
    bool deviceListsPending=false;
    std::atomic<bool> stopping{false}; bool busy=false;
    std::thread worker;
    std::function<float(int,int)> sendGain;
    ez::mix::ChannelEqBank eq;
    ez::micchain::MicChain micChain;
    // Set at startup, read by the worker, and released only after it joins.
    bool micChainActive=false;
    ezmix::MeterModel meter, leftMeter, rightMeter;
    std::atomic<unsigned> liveSlots{0};
    void refreshDevices(){
        int s=sourceSlot.getSelectedId()-1,b=busSlot.getSelectedId()-1;
        if (s<0 || b<0 || busy || sourceDevice.isPopupActive() || busDevice.isPopupActive()) {
            deviceListsPending=true;
            return;
        }
        deviceListsPending=false;
        inputs.clear();outputs.clear();sourceDevice.clear(juce::dontSendNotification);busDevice.clear(juce::dontSendNotification);
        inputs.add("");outputs.add("");sourceDevice.addItem("Unassigned",1);busDevice.addItem("Unassigned",1);
        for(int i=0;i<lastEndpoints.size();++i){auto e=lastEndpoints[i];auto id=e["id"].toString(),name=e["name"].toString();
            inputs.add(id);sourceDevice.addItem(name+(e["flow"].toString()=="playback"?" · loopback":" · input"),inputs.size());
            if(e["flow"].toString()=="playback"){outputs.add(id);busDevice.addItem(name,outputs.size());}}
        auto select=[](juce::ComboBox& box,juce::StringArray& ids,String current){
            auto i=ids.indexOf(current);if(i<0){ids.add(current);box.addItem("Disconnected device",ids.size());i=ids.size()-1;}
            box.setSelectedId(i+1,juce::dontSendNotification);};
        select(sourceDevice,inputs,sourceIds[s]);select(busDevice,outputs,b==6?personalB:destIds[b]);updateListening();
    }
    bool isRecordingSource(const String& id) const {
        for (const auto& endpoint:*lastEndpoints.getArray())
            if (endpoint["id"].toString()==id) return endpoint["flow"].toString()=="recording";
        return false;
    }
    bj::LiveMeterObserver meterObserver;
    std::array<std::atomic<uint64_t>,8> meterSampleAt{};
    std::array<std::atomic<uint64_t>,8> meterResumedAt{};
    std::array<uint64_t,8> displayedResume{};
    void toggle(){
        if(busy){stopping.store(true);power.setEnabled(false);status.setText("Stopping…",juce::dontSendNotification);return;}
        if(worker.joinable())worker.join();
        const auto spec=juce::var(new juce::DynamicObject());juce::Array<juce::var> sources,buses;
        std::vector<int> map;
        for(int i=0;i<8;++i)if(sourceIds[i].isNotEmpty()){
            auto s=juce::var(new juce::DynamicObject());s.getDynamicObject()->setProperty("endpoint",sourceIds[i]);
            juce::Array<juce::var> gains;for(int b=0;b<6;++b)gains.add(sendGain(i,b));
            s.getDynamicObject()->setProperty("gains",gains);sources.add(s);map.push_back(i);}
        for(const auto& id:destIds)buses.add(id);
        spec.getDynamicObject()->setProperty("sources",sources);spec.getDynamicObject()->setProperty("outputs",buses);
        spec.getDynamicObject()->setProperty("personal_b",personalB);
        spec.getDynamicObject()->setProperty("listen_b",listenB.load());
        bj::PersonalMicTap tap;
        selectedMonitorGain=0.f;
        if (sidetone.getSelectedId()>1) {
            if (!lastEndpoints.isArray() || !isRecordingSource(micInput()) || !tagFor || !monitorBlocked ||
                monitorBlocked() || destIds[0].isEmpty() ||
                (tagFor(destIds[0])!=ez::echo::Tag::ears && tagFor(personalB)!=ez::echo::Tag::ears)) {
                status.setText("Sidetone needs a microphone, a headphone output, and software routing only.",
                               juce::dontSendNotification);
                return;
            }
            constexpr float levels[]{0.f,0.f,.0316228f,.0630957f,.1258925f};
            selectedMonitorGain=levels[juce::jlimit(0,4,sidetone.getSelectedId())];
            const auto at=std::find(map.begin(),map.end(),ez::ChannelLabels::micIndex);
            tap.source=int(std::distance(map.begin(),at));
            tap.gain=[this](bool alternate){return (alternate?monitorGainB:monitorGainA).load();};
            refreshHeadphoneMonitor();
        }
        stopping.store(false);busy=true;power.setButtonText("Stop routing");power.setEnabled(true);
        sourceDevice.setEnabled(false);busDevice.setEnabled(false);sourceSlot.setEnabled(false);busSlot.setEnabled(false);
        processMic.setEnabled(false);
        sidetone.setEnabled(false);
        status.setText("Opening selected audio devices…",juce::dontSendNotification);
        juce::Component::SafePointer<EZPatchBay> safe(this);
        prepareProcessors(processMic.getToggleState() && micInput().isNotEmpty());
        if (onMeterRoute) onMeterRoute(spec);
        meter.reset();
        leftMeter.reset();
        rightMeter.reset();
        for (auto& stamp:meterSampleAt) stamp.store(0);
        for (auto& stamp:meterResumedAt) stamp.store(0);
        displayedResume.fill(0);
        worker=std::thread([this,safe,spec,map,tap,observer=meterObserver]{
            auto result=bj::runLiveMix(spec,stopping,0,[this,safe,map]{
                unsigned slots = 0;
                for (const int slot : map) slots |= 1u << slot;
                liveSlots.store(slots);
                juce::MessageManager::callAsync([safe]{
                if(safe && !safe->stopping.load())safe->status.setText("Routing live",juce::dontSendNotification);});},
                [this,map](int source,int bus){return sendGain(map[source],bus);},[this]{return listenB.load();},
                false, [this,map](int source, float* stereo, int frames) {
                    processSource(map[source], stereo, frames);
                },tap,&personalMute,observer);
            liveSlots.store(0);
            juce::MessageManager::callAsync([safe,result]{
                if (!safe) return;
                if (safe->onMeterRoute) safe->onMeterRoute({});
                safe->busy=false;safe->power.setEnabled(true);safe->power.setButtonText("Start routing");
                for(auto* c:{&safe->sourceDevice,&safe->busDevice,&safe->sourceSlot,&safe->busSlot})c->setEnabled(true);
                safe->status.setText(bool(result["ok"])?"Routing stopped":result["error"].toString(),juce::dontSendNotification);
                safe->refreshDevices();
                safe->processMic.setEnabled(true);
                safe->sidetone.setEnabled(true);
                safe->selectedMonitorGain=0.f;
                safe->refreshHeadphoneMonitor();
            });
        });
    }
public:
    EZPatchBay(std::function<float(int,int)> gain):sendGain(std::move(gain)){
        sourceLabel.setText("Source assignment",juce::dontSendNotification);busLabel.setText("Output assignment",juce::dontSendNotification);
        for(auto* c:std::initializer_list<juce::Component*>{&sourceSlot,&sourceDevice,&busSlot,&busDevice,&sourceLabel,&busLabel,&status,&power,&listening,&processMic,&sidetone})addAndMakeVisible(c);
        sourceSlot.addItemList(ez::ChannelLabels().labelList(),1);
        busSlot.addItemList({"Personal A","Audience","Voice chat","VOD 1","VOD 2","VOD 3","Personal B"},1);
        sourceSlot.setName("Source slot");sourceDevice.setName("Source endpoint");busSlot.setName("Bus slot");busDevice.setName("Bus playback endpoint");
        sourceSlot.setSelectedId(1,juce::dontSendNotification);busSlot.setSelectedId(1,juce::dontSendNotification);
        sourceSlot.onChange=busSlot.onChange=[this]{
            sourceDevice.hidePopup();
            busDevice.hidePopup();
            refreshDevices();
        };
        sourceDevice.onChange=[this]{int i=sourceDevice.getSelectedId()-1;if(i>=0)sourceIds[sourceSlot.getSelectedId()-1]=inputs[i];};
        busDevice.onChange=[this]{int i=busDevice.getSelectedId()-1;if(i>=0){int slot=busSlot.getSelectedId()-1;if(slot==6)personalB=outputs[i];else destIds[slot]=outputs[i];updateListening();}};
        listening.setName("Switch personal listening output");listening.onClick=[this]{listenB.store(!listenB.load());updateListening();};
        processMic.setTitle("Use profile mic processing when software routing starts");
        processMic.setTooltip("Applies the profile's microphone processing to the assigned microphone. Set before starting software routing.");
        sidetone.setName("Headphone sidetone");
        sidetone.setTitle("Headphone sidetone level");
        sidetone.setTooltip("Raw microphone monitoring on the selected headphone output. Set the regular Personal microphone fader to zero to avoid two microphone paths.");
        sidetone.addItemList({"Sidetone off","Sidetone -30 dB","Sidetone -24 dB","Sidetone -18 dB"},1);
        sidetone.setSelectedId(1,juce::dontSendNotification);
        power.onClick=[this]{toggle();};refreshDevices();
    }
    ~EZPatchBay()override{stopping.store(true);if(worker.joinable())worker.join();}
    ez::mix::ChannelEqBank& channelEq() { return eq; }
    const ez::mix::ChannelEqBank& channelEq() const { return eq; }
    void bindHeadphoneMonitor(std::function<ez::echo::Tag(const String&)> tag,
                              std::function<bool()> blocked) {
        tagFor=std::move(tag);
        monitorBlocked=std::move(blocked);
    }
    void refreshHeadphoneMonitor() {
        const bool allowed=selectedMonitorGain>0.f && tagFor && monitorBlocked && !monitorBlocked();
        const auto level=[&](const String& endpoint) {
            return allowed && endpoint.isNotEmpty() && tagFor(endpoint)==ez::echo::Tag::ears
                ? selectedMonitorGain : 0.f;
        };
        monitorGainA.store(level(destIds[0]));
        monitorGainB.store(level(personalB));
    }
    static bool checkHeadphoneInterlock() {
        using ez::echo::Tag;
        bool blocked=false;
        EZPatchBay fixture([](int,int){return 0.f;});
        fixture.destIds[0]="fixture-headphones";
        fixture.personalB="fixture-speakers";
        fixture.bindHeadphoneMonitor([](const String& id) {
            if (id=="fixture-headphones") return Tag::ears;
            if (id=="fixture-speakers") return Tag::speaker;
            return Tag::unknown;
        },[&]{return blocked;});
        fixture.refreshHeadphoneMonitor();
        if (fixture.monitorGainA.load()!=0.f || fixture.monitorGainB.load()!=0.f) return false;
        fixture.selectedMonitorGain=.125f;
        fixture.refreshHeadphoneMonitor();
        if (fixture.monitorGainA.load()!=.125f || fixture.monitorGainB.load()!=0.f) return false;
        fixture.personalB="fixture-unknown";
        fixture.refreshHeadphoneMonitor();
        if (fixture.monitorGainB.load()!=0.f) return false;
        blocked=true;
        fixture.refreshHeadphoneMonitor();
        return fixture.monitorGainA.load()==0.f && fixture.monitorGainB.load()==0.f;
    }
    std::function<void(const juce::var&)> onMeterRoute;
    void setMeterObserver(bj::LiveMeterObserver observer) noexcept { meterObserver = observer; }
    bool routingLive() const noexcept { return liveSlots.load() != 0; }
    void clearMeterClip(int slot, int lane) noexcept {
        (lane == 0 ? leftMeter : rightMeter).clearClip(slot);
    }
    void setMicSettings(const ez::micchain::MicChainSettings& settings) { micChain.setSettings(settings); }
    void prepareProcessors(bool useMicChain) {
        eq.prepare(bj::liveMixSampleRate);
        micChainActive=useMicChain;
        if (micChainActive) micChain.prepare(bj::liveMixSampleRate,256,2);
    }
    void processSource(int slot, float* stereo, int frames) {
        if (slot == ez::ChannelLabels::micIndex) {
            if (micChainActive) micChain.process(stereo,frames);
        } else {
            eq.process(slot, stereo, frames, 2);
        }
        const auto now=ezmix::meterClockNs();
        const auto previous=meterSampleAt[size_t(slot)].load(std::memory_order_relaxed);
        if (!previous || now-previous>=ezmix::MeterFeed::expiryNs)
            meterResumedAt[size_t(slot)].store(now,std::memory_order_release);
        meter.feedStereo(slot, stereo, static_cast<std::size_t>(frames), leftMeter, rightMeter);
        meterSampleAt[size_t(slot)].store(now,std::memory_order_release);
    }
    void tickMeter(float elapsed) {
        for (int slot=0;slot<int(displayedResume.size());++slot) {
            const auto resumed=meterResumedAt[size_t(slot)].load(std::memory_order_acquire);
            if (resumed==displayedResume[size_t(slot)]) continue;
            displayedResume[size_t(slot)]=resumed;
            meter.resetDisplay(slot);
            leftMeter.resetDisplay(slot);
            rightMeter.resetDisplay(slot);
        }
        meter.tick(elapsed);
        leftMeter.tick(elapsed);
        rightMeter.tick(elapsed);
    }
    std::array<ezmix::MeterReading,2> stereoMeterReading(int slot) const {
        return {leftMeter.read(slot), rightMeter.read(slot)};
    }
    ezmix::MeterReading meterReading(int slot) const { return meter.read(slot); }
    bool liveMeterFresh(int slot,uint64_t now) const noexcept {
        const auto stamp=meterSampleAt[size_t(slot)].load(std::memory_order_acquire);
        return hasLiveMeter(slot) && stamp && (stamp>now || now-stamp<ezmix::MeterFeed::expiryNs);
    }
    bool hasLiveMeter(int slot) const { return (liveSlots.load() & (1u << slot)) != 0; }
    void setSourceLabels(const juce::StringArray& labels) {
        const int previous = sourceSlot.getSelectedId();
        sourceSlot.clear(juce::dontSendNotification);
        sourceSlot.addItemList(labels,1);
        sourceSlot.setSelectedId(previous,juce::dontSendNotification);
        refreshDevices();
    }
    bool canChangeAssignments() const { return !busy; }
    String micInput() const { return sourceIds[ez::ChannelLabels::micIndex]; }
    String audienceOutput() const { return destIds[1]; }
    bool assignMic(const String& id) {
        if (busy) return false;
        sourceIds[ez::ChannelLabels::micIndex] = id;
        refreshDevices();
        return true;
    }
    bool assignAudience(const String& id) {
        if (busy) return false;
        destIds[1] = id;
        refreshDevices();
        return true;
    }
    // Lane B5: the Listening Device strip. A is Personal output 0, B is the second Personal output. Switching is the same
    // act as the "Listening A / B" button: it flips listenB and nothing else.
    bool listeningIsB() const { return listenB.load(); }
    // The Listening mute button and shortcut both end here. The gate lives for the whole bay, so a mute set before routing starts holds.
    void setListeningMuted(bool on) noexcept { personalMute.setListeningMuted(on); }
    bool listeningMuted() const noexcept { return personalMute.isListeningMuted(); }
    bool selectListening(bool wantB) {
        if (wantB && (personalB.isEmpty() || destIds[0].isEmpty())) return false;
        listenB.store(wantB);
        updateListening();
        return true;
    }
    bool assignPersonalOutput(int slot, const String& id) {
        if (busy || slot < 0 || slot > 1) return false;
        (slot == 0 ? destIds[0] : personalB) = id;
        updateListening();
        refreshDevices();
        return true;
    }
    juce::var assignments()const {
        auto profile=juce::var(new juce::DynamicObject());juce::Array<juce::var> sources,buses;
        for(auto& id:sourceIds)sources.add(id);for(auto& id:destIds)buses.add(id);
        profile.getDynamicObject()->setProperty("sources",sources);profile.getDynamicObject()->setProperty("outputs",buses);profile.getDynamicObject()->setProperty("personal_b",personalB);profile.getDynamicObject()->setProperty("listen_b",listenB.load());return profile;
    }
    bool restoreAssignments(const juce::var& profile){
        if(busy || !profile["sources"].isArray() || !profile["outputs"].isArray() || profile["sources"].size()!=8 || profile["outputs"].size()!=6)return false;
        for(auto key:{"sources","outputs"})for(auto& v:*profile[key].getArray())if(!v.isString())return false;
        if(profile.hasProperty("personal_b")&&!profile["personal_b"].isString())return false;
        if(profile.hasProperty("listen_b")&&!profile["listen_b"].isBool())return false;
        // Loading another setup never opts the operator into processing a newly assigned mic.
        processMic.setToggleState(false,juce::dontSendNotification);
        sidetone.setSelectedId(1,juce::dontSendNotification);
        personalB=profile["personal_b"].toString();listenB.store(bool(profile["listen_b"]));
        for(int i=0;i<8;++i)sourceIds[i]=profile["sources"][i].toString();
        for(int i=0;i<6;++i)destIds[i]=profile["outputs"][i].toString();
        refreshDevices();return true;
    }
    void updateEndpoints(const juce::var& items){
        auto keys=[](const juce::var& endpoints) {
            juce::StringArray result;
            for (int i=0;i<endpoints.size();++i)
                result.add(endpoints[i]["id"].toString()+"\n"+endpoints[i]["name"].toString()+
                           "\n"+endpoints[i]["flow"].toString());
            return result;
        };
        deviceListsPending = deviceListsPending || keys(lastEndpoints)!=keys(items);
        lastEndpoints=items;
        if (deviceListsPending) refreshDevices();
    }
    void resized()override{
        auto area=getLocalBounds().reduced(12,3);
        int half=area.getWidth()/2;auto left=area.removeFromLeft(half).withTrimmedRight(8);auto right=area;
        auto assign=[](juce::Rectangle<int> b,juce::Label& title,juce::ComboBox& slot,juce::ComboBox& device){
            title.setBounds(b.removeFromTop(24));auto row=b.removeFromTop(32);slot.setBounds(row.removeFromLeft(juce::jmin(104,row.getWidth()/3)).reduced(1));device.setBounds(row.reduced(1));};
        assign(left,sourceLabel,sourceSlot,sourceDevice);assign(right,busLabel,busSlot,busDevice);
        auto bottom=getLocalBounds().reduced(13,3).withTrimmedTop(62);power.setBounds(bottom.removeFromLeft(130).withHeight(30));bottom.removeFromLeft(6);listening.setBounds(bottom.removeFromLeft(100).withHeight(30));bottom.removeFromLeft(6);status.setBounds(bottom.withHeight(30));
        auto processing=getLocalBounds().reduced(13,3).withTrimmedTop(96).withHeight(30);
        processMic.setBounds(processing.removeFromLeft(225));
        sidetone.setBounds(processing.removeFromLeft(154));
    }
};
