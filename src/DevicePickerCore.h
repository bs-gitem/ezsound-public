#pragma once
#include <JuceHeader.h>
#include "DataFolder.h"
#include <array>
#include <vector>
#include <functional>
#include "ezEndpointPolicy.h"

// EZS-007 device picker: the pure part. No Windows calls, no registry, no Core Audio.
//   - Picker: lists outputs and mic inputs from a Store, refuses loop endpoints, then asks the Store to save.
//   - Presets: "Stream (ears)" and "Chill (speakers)". Each stores one output id and an optional mic mute state.
//     Data lives in %APPDATA%\EZSound\presets.json. Both presets start EMPTY: EZ Sound never picks a device for the user.
// The real Store (DevicePicker.h) saves the output with ez::route::setOutput and the mic id under
// HKCU\SOFTWARE\EZSound\13\23\devices\user_selected_capture. It never changes a Windows default device.
// `ezSound.exe --mixer policy-check` runs coreCheck() with a fake Store.
namespace ez { namespace devices {

constexpr const wchar_t* kOutputValue=L"user_selected_playback";
constexpr const wchar_t* kMicValue=L"user_selected_capture";

// Facts about one Windows endpoint, as Core Audio reports them.
struct Device {
    juce::String id,name;
    bool active=false;
    bool engineCapture=false;     // the FxSound virtual device
    bool supportsPlayback=true;   // outputs only: mix format has at least two channels
    endpoint::Driver driver=endpoint::Driver::legacyDisplayName;
};

// Empty text = the endpoint may be chosen. Otherwise the reason it is refused.
// Outputs use the same rule as the engine (ezEndpointPolicy.h), so the picker can never store an output
// that the engine would refuse.
inline juce::String outputRefusal(const Device& d){
    const auto id=d.id.toWideCharPointer(); const auto name=d.name.toWideCharPointer();
    const endpoint::Candidate c{id,name,d.active,d.engineCapture,d.supportsPlayback,d.driver};
    if(endpoint::usable(c))return {};
    const auto* text=endpoint::refusalText(id,&c);
    return text?juce::String(text):juce::String("This output cannot be used.");
}
// A mic input is refused when it is not active, or when it carries a mixer or engine mix back in
// (for example a BEACN Mix Create capture channel). That would make an echo loop.
inline juce::String micRefusal(const Device& d){
    if(d.id.isEmpty())return "Choose a mic input.";
    if(!d.active)return "This input is not connected.";
    if(endpoint::formsLoop(d.name.toWideCharPointer(),d.engineCapture))return "This input carries a mixer mix back in. It would make an echo loop.";
    return {};
}

class Store {
public:
    virtual ~Store()=default;
    virtual std::vector<Device> outputs()=0;
    virtual std::vector<Device> inputs()=0;
    virtual juce::String storedOutput()=0;
    virtual juce::String storedMic()=0;
    // Return empty text on success, else the error.
    virtual juce::String saveOutput(const juce::String& id)=0;
    virtual juce::String saveMic(const juce::String& id)=0;
};

class Picker {
public:
    explicit Picker(Store& s):store(s){}
    std::vector<Device> outputs(){return store.outputs();}
    std::vector<Device> inputs(){return store.inputs();}
    juce::String selectAudience(const juce::String& id, const std::function<bool(const juce::String&)>& assign) {
        if (id.isEmpty()) return assign(id) ? juce::String() : juce::String("Stop routing before changing devices.");
        for (const auto& d : store.outputs()) {
            if (d.id != id) continue;
            const auto why = outputRefusal(d);
            if (why.isNotEmpty()) return why;
            return assign(id) ? juce::String() : juce::String("Stop routing before changing devices.");
        }
        return "No Audience Mix output with that id.";
    }

    // Empty text = saved. Never saves a refused endpoint.
    juce::String selectOutput(const juce::String& id){
        for(const auto& d:store.outputs())
            if(d.id==id){auto why=outputRefusal(d);return why.isNotEmpty()?why:store.saveOutput(id);}
        return "No output with that id.";
    }
    juce::String selectMic(const juce::String& id){
        for(const auto& d:store.inputs())
            if(d.id==id){auto why=micRefusal(d);return why.isNotEmpty()?why:store.saveMic(id);}
        return "No mic input with that id.";
    }
private:
    Store& store;
};

class Presets {
public:
    // micMute: -1 = leave the mic as it is, 0 = unmute, 1 = mute. EZS-005 (mute model) applies it; this ticket stores it.
    struct Preset { juce::String key,label,outputId,outputName; int micMute=-1; };
    static constexpr int count=2;

    static juce::File defaultFile(){
        return ::ezs::dataFolder().getChildFile("presets.json");
    }
    explicit Presets(juce::File f=defaultFile()):file(std::move(f)){resetDefaults();load();}

    void resetDefaults(){list={Preset{"stream","Stream (ears)",{},{},-1},Preset{"chill","Chill (speakers)",{},{},-1}};}
    int indexOf(const juce::String& key)const{for(int i=0;i<count;++i)if(list[size_t(i)].key==key)return i;return -1;}
    const Preset& at(int i)const{return list[size_t(i)];}
    bool isSet(int i)const{return list[size_t(i)].outputId.isNotEmpty();}

    // Stores an output in a preset. Saves the file. The caller passes only an output the picker accepts.
    bool assign(int i,const Device& output,int micMute=-1,bool persist=true){
        if(i<0||i>=count||outputRefusal(output).isNotEmpty())return false;
        auto& p=list[size_t(i)];p.outputId=output.id;p.outputName=output.name;p.micMute=juce::jlimit(-1,1,micMute);
        return persist?save():true;
    }
    bool clear(int i,bool persist=true){
        if(i<0||i>=count)return false;
        auto& p=list[size_t(i)];p.outputId.clear();p.outputName.clear();p.micMute=-1;
        return persist?save():true;
    }
    // One click: select the preset's output through the picker. Empty text = done.
    juce::String apply(int i,Picker& picker)const{
        if(i<0||i>=count)return "No such preset.";
        if(!isSet(i))return list[size_t(i)].label+" has no output yet.";
        return picker.selectOutput(list[size_t(i)].outputId);
    }

    juce::var snapshot() const {
        juce::Array<juce::var> rows;
        for(auto& p:list){auto* o=new juce::DynamicObject();o->setProperty("key",p.key);o->setProperty("label",p.label);
            o->setProperty("output_id",p.outputId);o->setProperty("output_name",p.outputName);o->setProperty("mic_mute",p.micMute);rows.add(juce::var(o));}
        return rows;
    }
    bool save()const{
        auto* root=new juce::DynamicObject();root->setProperty("version",1);root->setProperty("presets",snapshot());
        if(!file.getParentDirectory().createDirectory())return false;
        return file.replaceWithText(juce::JSON::toString(juce::var(root),false));
    }
    // Bad or partial data keeps the empty defaults. Labels are fixed; only ids and mute state load.
    bool load(){
        if(!file.existsAsFile())return false;
        auto v=juce::JSON::parse(file.loadFileAsString());
        return int(v["version"]) == 1 && restore(v["presets"]);
    }
    bool restore(const juce::var& presets) {
        const auto* rows=presets.getArray();
        if(rows==nullptr||rows->size()!=count)return false;
        auto next=list;
        std::array<bool,count> seen{};
        for(const auto& r:*rows){
            const int i=indexOf(r["key"].toString());
            if(i<0 || seen[i] || !r["output_id"].isString() ||
               (r.hasProperty("output_name") && !r["output_name"].isString()) ||
               (r.hasProperty("mic_mute") && !r["mic_mute"].isInt()))return false;
            seen[i]=true;
            auto& p=next[size_t(i)];p.outputId=r["output_id"].toString();p.outputName=r["output_name"].toString();
            p.micMute=r.hasProperty("mic_mute")?juce::jlimit(-1,1,int(r["mic_mute"])):-1;
        }
        list=next;return true;
    }
private:
    juce::File file;
    std::array<Preset,count> list;
};

// Fake Store for offline checks. Records every save.
class FakeStore final : public Store {
public:
    std::vector<Device> outs,ins;
    juce::String output,mic;
    juce::StringArray saves;   // "output:<id>" or "mic:<id>"
    std::vector<Device> outputs() override{return outs;}
    std::vector<Device> inputs() override{return ins;}
    juce::String storedOutput() override{return output;}
    juce::String storedMic() override{return mic;}
    juce::String saveOutput(const juce::String& id) override{saves.add("output:"+id);output=id;return {};}
    juce::String saveMic(const juce::String& id) override{saves.add("mic:"+id);mic=id;return {};}
};

// Offline proof. `expect` is the policy-check reporter. Uses a temp presets file, never the user's own.
template<class Expect>
inline void coreCheck(Expect&& expect){
    FakeStore s;
    s.outs={{"tv","Living Room TV (NVIDIA High Definition Audio)",true,false,true},
            {"game","Game (BEACN Mix Create)",true,false,true},
            {"fx","FxSound Speakers (FxSound Audio Enhancer)",true,true,true},
            {"old","Headset (USB)",false,false,true},
            {"mono","Mono output",true,false,false},
            {"k32","Sceptre K32 (NVIDIA High Definition Audio)",true,false,true}};
    s.ins={{"usbmic","Microphone (USB Condenser Microphone)",true,false},
           {"stream","Stream Mix (BEACN Mix Create)",true,false},
           {"gone","Microphone (G435)",false,false}};
    Picker p(s);

    // Positive control: the fake list really contains loop endpoints, so the refusal cases below can fail.
    expect(endpoint::formsLoop(L"Game (BEACN Mix Create)",false) && endpoint::formsLoop(L"Stream Mix (BEACN Mix Create)",false),
           "picker control: the fake list holds loop endpoints");
    expect(p.outputs().size()==6 && p.inputs().size()==3,"picker shows every endpoint, usable or not");

    expect(p.selectOutput("game").isNotEmpty(),"picker refuses a BEACN channel as the output");
    expect(p.selectOutput("fx").isNotEmpty(),"picker refuses the engine endpoint as the output");
    expect(p.selectOutput("old").isNotEmpty(),"picker refuses an inactive output");
    expect(p.selectOutput("mono").isNotEmpty(),"picker refuses an output with an unsupported format");
    expect(p.selectOutput("nope").isNotEmpty(),"picker refuses an unknown output id");
    expect(p.selectMic("stream").isNotEmpty(),"picker refuses a mixer capture channel as the mic");
    expect(p.selectMic("gone").isNotEmpty(),"picker refuses a disconnected mic");
    expect(s.saves.isEmpty(),"a refused choice saves nothing");

    expect(p.selectOutput("tv").isEmpty() && s.output=="tv","picker saves a usable output");
    expect(p.selectMic("usbmic").isEmpty() && s.mic=="usbmic","picker saves a usable mic");
    expect(s.saves.size()==2,"one save per accepted choice");

    auto tmp=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ezsound-presets-check.json");
    tmp.deleteFile();
    {
        Presets pr(tmp);
        expect(!pr.isSet(0) && !pr.isSet(1),"presets start empty (EZ Sound does not pick for the user)");
        expect(pr.at(0).label=="Stream (ears)" && pr.at(1).label=="Chill (speakers)","preset labels");
        expect(pr.apply(0,p).isNotEmpty(),"an empty preset does not select anything");
        expect(!pr.assign(1,s.outs[1]),"a loop endpoint cannot be stored in a preset");
        expect(pr.assign(0,s.outs[0],1) && pr.assign(1,s.outs[5]),"usable outputs are stored in presets");
    }
    {
        Presets again(tmp);
        expect(again.at(0).outputId=="tv" && again.at(0).micMute==1 && again.at(1).outputId=="k32","presets survive a reload");
        s.saves.clear();
        expect(again.apply(1,p).isEmpty() && s.output=="k32" && s.saves.size()==1,"one click applies the Chill preset through the picker");
        // A preset file edited by hand to hold a loop endpoint is still refused at apply time.
        tmp.replaceWithText(R"({"version":1,"presets":[{"key":"stream","output_id":"game"},{"key":"chill","output_id":"k32"}]})");
        Presets edited(tmp);s.saves.clear();
        expect(edited.apply(0,p).isNotEmpty() && s.saves.isEmpty(),"a hand-edited loop endpoint in presets.json is refused");
        tmp.replaceWithText("not json");
        Presets broken(tmp);
        expect(!broken.isSet(0) && !broken.isSet(1),"bad presets.json falls back to empty presets");
    }
    tmp.deleteFile();
}

}}
