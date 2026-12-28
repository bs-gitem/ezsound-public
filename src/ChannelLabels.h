#pragma once
#include <JuceHeader.h>
#include "DataFolder.h"
#include "EZEdition.h"
#include "LocalProgramPath.h"
#include <array>
#include <cstdio>
#include <map>

namespace juce { Image juce_createIconForFile (const File& file); }

// One source of truth for channel ids, display labels, hidden flags, icon source paths and page order.
// Channel ids stay fixed (routing indexes them 0..7). Only display position and text change.
// Data lives in %APPDATA%\EZSound\channels.json. Bad or missing data falls back to compiled defaults.
namespace ez {
// Caches extracted Windows exe icons in memory so painting and strip refreshes never re-read the binary.
class ExeIconCache {
public:
    juce::Image iconFor(const juce::String& path){
        const auto trimmed=path.trim();
        if (!isLocalProgramPath(trimmed.toWideCharPointer())) return {};
        const auto key=trimmed.toLowerCase();
        if(key.isEmpty())return {};
        if(auto it=cache.find(key);it!=cache.end()){++hitCount;return it->second;}
        juce::Image im;
        const juce::File f(trimmed);
        if(f.existsAsFile())im=juce::juce_createIconForFile(f);
        cache.emplace(key,im);
        return im;
    }
    int hits()const{return hitCount;}
    size_t size()const{return cache.size();}
private:
    std::map<juce::String,juce::Image> cache;
    int hitCount=0;
};

class ChannelLabels {
public:
    static constexpr int count=8;
    static constexpr int micIndex=5;
    struct Channel { juce::String id,label,icon; bool hidden=false; };

    static juce::File defaultFile(){
        return ::ezs::dataFolder().getChildFile("channels.json");
    }
    explicit ChannelLabels(juce::File file=defaultFile()):store(std::move(file)){resetDefaults();load();}

    // Display order: page 1 = Mic, Game, Chat, Music. Page 2 = System, Browser, External, hidden slot.
    void resetDefaults(){
        const char* d[][3]{{"mic","Mic",""},{"game","Game",""},{"chat","Chat",""},{"music","Music",""},
                           {"system","System",""},{"browser","Browser",""},{"aux1","External",""},{"aux2","Spare",""}};
        for(int p=0;p<count;++p)order[size_t(p)]={d[p][0],d[p][1],d[p][2],false};
        order[7].hidden=true;
    }
    // Channel index (0..7 in routing order) -> display position.
    static const juce::StringArray& ids(){
        static const juce::StringArray v{"system","browser","music","game","chat","mic","aux1","aux2"};
        return v;
    }
    // Strip header icon by channel ID, never by a position number. An unknown ID gives "plug".
    static juce::String headerIcon(const juce::String& id){
        static const std::map<juce::String,juce::String> icons{
            {"mic","mic"},{"chat","message-circle"},{"music","music-2"},{"browser","globe"},
            {"game","gamepad-2"},{"system","monitor"},{"aux1","plug"},{"aux2","plug"}};
        const auto it=icons.find(id);
        return it!=icons.end()?it->second:juce::String("plug");
    }
    int positionOf(int ch)const{
        for(int p=0;p<count;++p)if(order[size_t(p)].id==ids()[ch])return p;
        return ch;
    }
    int channelAt(int pos)const{return ids().indexOf(order[size_t(pos)].id);}
    const Channel& at(int ch)const{return order[size_t(positionOf(ch))];}
    const Channel& atPosition(int pos)const{return order[size_t(pos)];}
    juce::String label(int ch)const{return at(ch).label;}
    bool hidden(int ch)const{return at(ch).hidden;}
    juce::String iconPath(int ch)const{return at(ch).icon;}
    // Labels in channel (routing) order, for combo boxes and names.
    juce::StringArray labelList()const{juce::StringArray s;for(int i=0;i<count;++i)s.add(label(i));return s;}
    // Labels in display order. A hidden slot gives an empty string.
    std::array<juce::String,count> displayLabels()const{
        std::array<juce::String,count> r;
        for(int p=0;p<count;++p)r[size_t(p)]=order[size_t(p)].hidden?juce::String():order[size_t(p)].label;
        return r;
    }
    // delta -1 = earlier, +1 = later. Returns true when the order changed. Saves on change.
    bool move(int ch,int delta,bool persist=true){
        if(ch<0||ch>=count||delta==0||delta<=-count||delta>=count)return false;
        const int p=positionOf(ch),q=p+delta;
        if(q<0||q>=count)return false;
        std::swap(order[size_t(p)],order[size_t(q)]);
        if(persist)save();
        return true;
    }
    bool resetOrder(bool persist=true) {
        ChannelLabels defaults{juce::File()};
        auto next = order;
        for (int pos=0;pos<count;++pos) next[pos]=at(defaults.channelAt(pos));
        order=std::move(next);
        return !persist || save();
    }
    void setLabel(int ch,const juce::String& text,bool persist=true){
        if(!valid(text))return;
        order[size_t(positionOf(ch))].label=text;if(persist)save();
    }
    void setIconPath(int ch,const juce::String& path,bool persist=true){
        order[size_t(positionOf(ch))].icon=path.trim();if(persist)save();
    }
    juce::var snapshot() const {
        juce::Array<juce::var> rows;
        for(auto& c:order){auto* o=new juce::DynamicObject();o->setProperty("id",c.id);o->setProperty("label",c.label);
            o->setProperty("hidden",c.hidden);o->setProperty("icon",c.icon);rows.add(juce::var(o));}
        return rows;
    }
    bool save()const{
        if (store == juce::File()) return true;
        auto* root=new juce::DynamicObject();root->setProperty("version",1);root->setProperty("channels",snapshot());
        if(!store.getParentDirectory().createDirectory())return false;
        return store.replaceWithText(juce::JSON::toString(juce::var(root),false));
    }
    bool load(){
        if(!store.existsAsFile())return false;
        return restore(juce::JSON::parse(store.loadFileAsString())["channels"]);
    }
    bool restore(const juce::var& rowsVar) {
        const auto* rows=rowsVar.getArray();
        if(!rows||rows->size()!=count)return false;
        std::array<Channel,count> next;juce::StringArray seen;
        for(int p=0;p<count;++p){
            const juce::var r=(*rows)[p];Channel c{r["id"].toString(),r["label"].toString(),r["icon"].toString(),bool(r["hidden"])};
            if(!r["id"].isString() || !r["label"].isString() ||
               (r.hasProperty("icon") && !r["icon"].isString()) ||
               (r.hasProperty("hidden") && !r["hidden"].isBool()) ||
               ids().indexOf(c.id)<0||seen.contains(c.id)||!valid(c.label))return false;
            seen.add(c.id);next[size_t(p)]=c;
        }
        order=next;return true;
    }
    // A label must be non-empty and must never contain the word "Aux".
    static bool valid(const juce::String& s){return s.trim().isNotEmpty()&&!s.containsIgnoreCase("aux");}
    // Strict validation of an explicit channels.json file without silent fallback.
    static juce::String checkFile(const juce::File& file){
        if(!file.existsAsFile())return "channels file missing";
        auto v=juce::JSON::parse(file.loadFileAsString());
        auto* rows=v["channels"].getArray();
        if(!rows||rows->size()!=count)return "channels array missing or wrong count";
        juce::StringArray seen;
        for(int p=0;p<count;++p){
            const juce::var r=(*rows)[p];
            const auto id=r["id"].toString(),lbl=r["label"].toString();
            if(ids().indexOf(id)<0||seen.contains(id))return "invalid or duplicate channel id";
            if(lbl.containsIgnoreCase("aux"))return "a label contains Aux";
            if(!valid(lbl))return "invalid label";
            seen.add(id);
        }
        ChannelLabels c(file);
        if(!c.load())return "failed to load channels file";
        for(int i=0;i<count;++i)if(c.label(i).containsIgnoreCase("aux"))return "a label contains Aux";
        for(auto& l:c.displayLabels())if(l.containsIgnoreCase("aux"))return "a display label contains Aux";
        return {};
    }
    // Offline proof used by rack-check and label-check. Uses a temp file, never the user's own channels.json.
    static juce::String selfCheck(){
        auto tmp=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ezsound-label-check.json");
        tmp.deleteFile();
        ChannelLabels c(tmp);
        const int music=ids().indexOf("music"),aux1=ids().indexOf("aux1"),aux2=ids().indexOf("aux2");
        if(c.label(music)!="Music")return "music label is not Music";
        if(c.label(aux1)!="External")return "aux1 label is not External";
        if(!c.hidden(aux2))return "aux2 is not hidden";
        for(int i=0;i<count;++i)if(c.label(i).containsIgnoreCase("aux"))return "a label contains Aux";
        for(auto& l:c.displayLabels())if(l.containsIgnoreCase("aux"))return "a display label contains Aux";
        const char* expectedOrder[]{"mic","game","chat","music","system","browser","aux1","aux2"};
        for(int p=0;p<count;++p)if(c.atPosition(p).id!=expectedOrder[p])return "default page order mismatch";
        c.setLabel(aux1,"Aux Test",false);
        if(c.label(aux1)!="External")return "an Aux label was accepted";
        const auto selfExe=juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFullPathName();
        c.setIconPath(music,selfExe,true);
        if(!c.move(music,-1)||c.positionOf(music)!=2)return "reorder failed";
        ChannelLabels again(tmp);
        const bool kept=again.positionOf(music)==2&&again.label(music)=="Music"&&again.iconPath(music)==selfExe;
        const auto fileErr=checkFile(tmp);
        tmp.deleteFile();
        if(!kept)return "order or icon path not kept after reload";
        if(fileErr.isNotEmpty())return "checkFile failed: "+fileErr;
        ExeIconCache icons;
        auto im1=icons.iconFor(selfExe),im2=icons.iconFor(selfExe);
        if(!im1.isValid()||im1.getWidth()<=0||im1.getHeight()<=0)return "exe icon extraction failed";
        if(icons.hits()!=1||icons.size()!=1||!im2.isValid())return "exe icon cache did not hit";
        if(icons.iconFor("C:\\ezsound-missing-icon-check.exe").isValid())return "missing exe returned an icon";
        return {};
    }
private:
    juce::File store;
    std::array<Channel,count> order;
};
}
