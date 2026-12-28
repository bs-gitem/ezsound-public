#pragma once
#include <JuceHeader.h>
#include "DataFolder.h"
#include <iostream>
#include <map>
#include "mix/EchoRule.h"

// EZS-008 echo guard. Rule only, no audio analysis, never changes audio, never mutes anything.
// Warn when the Mic channel is live on the Audience bus AND the active output is tagged "speaker".
// Tags ("speaker" / "ears" / unknown) live in %APPDATA%\EZSound\devices.json. Unknown = no warning.
// `ezSound.exe --mixer echo-check` runs check() (truth table + file round trip, offline).
namespace ez { namespace echo {

inline bool shouldWarn(bool micLiveOnAudience, Tag outputTag)
{
    return evaluate(micLiveOnAudience, outputTag).warn;
}

inline juce::String tagName(Tag t){return t==Tag::speaker?"speaker":t==Tag::ears?"ears":"unknown";}
inline Tag tagFromName(const juce::String& s){return s=="speaker"?Tag::speaker:s=="ears"?Tag::ears:Tag::unknown;}

class DeviceTags {
public:
    static juce::File defaultFile(){
        return ::ezs::dataFolder().getChildFile("devices.json");
    }
    explicit DeviceTags(juce::File f=defaultFile()):file(std::move(f)){load();}
    Tag tagOf(const juce::String& id)const{
        if(id.isEmpty())return Tag::unknown;
        const auto it=map.find(id);return it==map.end()?Tag::unknown:it->second;
    }
    // Returns false when the file cannot be written. Unknown removes the entry.
    bool set(const juce::String& id,Tag t){
        if(id.isEmpty())return false;
        if(t==Tag::unknown)map.erase(id);else map[id]=t;
        return save();
    }
private:
    bool save()const{
        auto* devices=new juce::DynamicObject();
        for(const auto& kv:map)devices->setProperty(juce::Identifier(kv.first),tagName(kv.second));
        auto* root=new juce::DynamicObject();root->setProperty("version",1);root->setProperty("devices",juce::var(devices));
        if(!file.getParentDirectory().createDirectory())return false;
        return file.replaceWithText(juce::JSON::toString(juce::var(root),false));
    }
    // Bad or partial data keeps the empty map (= unknown = no warning).
    void load(){
        if(!file.existsAsFile())return;
        auto v=juce::JSON::parse(file.loadFileAsString());
        auto* o=v["devices"].getDynamicObject();
        if(int(v["version"])!=1||o==nullptr)return;
        for(const auto& p:o->getProperties()){
            const auto t=tagFromName(p.value.toString());
            if(t!=Tag::unknown)map[p.name.toString()]=t;
        }
    }
    juce::File file;
    std::map<juce::String,Tag> map;
};

// Offline proof. Returns 0 when every check passes, else 2.
inline int check(){
    int bad=0;
    auto expect=[&](bool ok,const char* what){if(!ok){std::cerr<<"echo-check FAIL: "<<what<<std::endl;bad=1;}};
    const Tag tags[]={Tag::speaker,Tag::ears,Tag::unknown};
    for(bool live:{true,false})for(Tag t:tags){
        const bool want=live&&t==Tag::speaker;
        expect(shouldWarn(live,t)==want,(juce::String("truth table live=")+juce::String(int(live))+" tag="+tagName(t)).toRawUTF8());
    }
    auto tmp=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ezsound-devices-echo-check.json");
    tmp.deleteFile();
    {
        DeviceTags a(tmp);
        expect(a.tagOf("spk")==Tag::unknown,"no file = unknown");
        expect(a.set("spk",Tag::speaker)&&a.set("ear",Tag::ears),"tags save");
        expect(!a.set("",Tag::speaker),"empty id refused");
    }
    {
        DeviceTags b(tmp);
        expect(b.tagOf("spk")==Tag::speaker&&b.tagOf("ear")==Tag::ears&&b.tagOf("other")==Tag::unknown,"tags reload");
        expect(b.set("spk",Tag::unknown)&&DeviceTags(tmp).tagOf("spk")==Tag::unknown,"unknown removes the tag");
    }
    tmp.replaceWithText("not json");
    expect(DeviceTags(tmp).tagOf("ear")==Tag::unknown,"bad file = unknown");
    tmp.deleteFile();
    if (!bad) std::cout << "PASS echo-check: speaker and Audience cases and device tags" << std::endl;
    return bad?2:0;
}

}}
