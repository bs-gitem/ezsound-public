// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include "ChannelLabels.h"
#include "ProfileFile.h"
#include "mixmodel/AssignmentsModel.h"
#include "mixmodel/ListeningDeviceModel.h"
#include "mixmodel/LiveProfilesModel.h"
#include "mixmodel/RoutingTableModel.h"
#include "mixmodel/StripOrder.h"
#include "mixmodel/SubmixModel.h"

// EZS-027 slice 3: binds the six back-end models in mixmodel/ to the state the console already owns.
// Lead rulings (GRADES 2026-12-06 section 13): routing columns are the existing EZ Sound mix IDs; view metadata is a
// JSON file beside the existing profile files; the device profile is read-only (restore and duplicate yes, snapshot and
// remove refused); removing a profile moves its file to the Trash.
// This header has no UI. The console calls seed*/apply* around its own arrays, so there is one source of truth.
namespace ez::mixbind {
using Routes=std::array<std::array<bool,6>,8>;
inline const std::array<const char*,6> mixIds{"personal","audience","voice_chat","vod1","vod2","vod3"};

// Visible channel ids in display order (hidden slots left out).
inline std::vector<std::string> visibleIds(const ChannelLabels& labels) {
    std::vector<std::string> ids;
    for (int pos=0;pos<ChannelLabels::count;++pos)
        if (!labels.atPosition(pos).hidden) ids.push_back(labels.atPosition(pos).id.toStdString());
    return ids;
}

// ---- StripOrder <-> ChannelLabels. "listening" is always first and has no channel.
inline mixmodel::StripOrder seedOrder(const ChannelLabels& labels) {
    mixmodel::StripOrder order;
    std::vector<std::string> wanted{"listening"};
    for (auto& id : visibleIds(labels)) wanted.push_back(id);
    for (std::size_t target=0;target<wanted.size();++target) {
        order.append(wanted[target]);   // no-op when present
        const auto& ids=order.ids();
        const auto from=std::size_t(std::find(ids.begin(),ids.end(),wanted[target])-ids.begin());
        order.move(from,target);
    }
    return order;
}
inline void applyOrder(ChannelLabels& labels,const mixmodel::StripOrder& order) {
    int position=0;
    for (const auto& id : order.ids()) {
        const int channel=ChannelLabels::ids().indexOf(juce::String(id));
        if (channel<0 || labels.hidden(channel)) continue;
        labels.move(channel,position-labels.positionOf(channel),false);
        ++position;
    }
}

// ---- RoutingTableModel <-> the console routes array (routes[channel][mix], routing order).
// B11b re-seed rule: view.json holds the user's choices, so a re-seed fills only what the table does not hold.
//   held == nullptr: nothing is held yet, every cell comes from `routes` (first start, no view.json).
//   held != nullptr: a cell the table already holds keeps its value, unless the live cell changed since the last re-seed
//                    (`seen`): then the live value wins, because something changed it in this session.
//   A held row that names a source this console does not know (not a channel id) is kept, so the file never loses it.
inline mixmodel::RoutingTableModel seedRouting(const ChannelLabels& labels,const Routes& routes,
                                               const mixmodel::RoutingTableModel* held=nullptr,const Routes* seen=nullptr) {
    auto rows=visibleIds(labels);
    if (held)
        for (const auto& source : held->sources())
            if (ChannelLabels::ids().indexOf(juce::String(source))<0 && std::find(rows.begin(),rows.end(),source)==rows.end())
                rows.push_back(source);
    mixmodel::RoutingTableModel table(rows,{mixIds.begin(),mixIds.end()});
    for (const auto& source : rows) {
        const int channel=ChannelLabels::ids().indexOf(juce::String(source));
        for (std::size_t mix=0;mix<mixIds.size();++mix) {
            const auto kept=held ? held->get(source,mixIds[mix]) : std::nullopt;
            if (channel<0) { table.set(source,mixIds[mix],kept.value_or(false)); continue; }
            const bool live=routes[std::size_t(channel)][mix];
            const bool liveMoved=seen && (*seen)[std::size_t(channel)][mix]!=live;
            table.set(source,mixIds[mix],kept && !liveMoved ? *kept : live);
        }
    }
    return table;
}
// Returns the (channel,mix) cells that changed, so the caller sends only those through its own syncSend.
inline std::vector<std::pair<int,int>> applyRouting(const mixmodel::RoutingTableModel& table,Routes& routes) {
    std::vector<std::pair<int,int>> changed;
    for (const auto& source : table.sources()) {
        const int channel=ChannelLabels::ids().indexOf(juce::String(source));
        if (channel<0) continue;
        for (std::size_t mix=0;mix<mixIds.size();++mix) {
            const auto wanted=table.get(source,mixIds[mix]);
            if (wanted && routes[std::size_t(channel)][mix]!=*wanted) {
                routes[std::size_t(channel)][mix]=*wanted;
                changed.emplace_back(channel,int(mix));
            }
        }
    }
    return changed;
}

// ---- Listening device + submix, from the patch bay assignment document (outputs[0]=Personal A, outputs[1]=Audience).
// B11b re-seed rule: a slot or audience device the model already holds is a choice (loaded from view.json or picked in the
// mixer). It is kept, even when that device is not present today. The patch bay fills only an empty entry, or an entry
// whose patch bay value changed since the last re-seed (`seen`, the document as the last re-seed read it; void on the
// first call). `listeningMuted` and the A/B selection are applied only while the model holds no device or no selection.
inline void seedDevices(const juce::var& assignments,bool listeningMuted,
                        mixmodel::ListeningDeviceModel& listening,mixmodel::SubmixModel& submix,
                        const juce::var& seen=juce::var()) {
    using Slot=mixmodel::ListeningDeviceModel::Slot;
    const auto device=[](const juce::String& id){ return mixmodel::Device{id.toStdString(),id.toStdString()}; };
    // var::operator[](int) is unchecked, so read the outputs array through one guard (the first re-seed has no `seen`).
    const auto output=[](const juce::var& document,int index){
        const auto list=document["outputs"];
        return list.isArray() && index<list.size() ? list[index].toString() : juce::String();
    };
    const auto moved=[&](const juce::String& now,const juce::String& before){ return seen.isObject() && now!=before; };
    const bool holdsDevice=!listening.device(Slot::A).id.empty() || !listening.device(Slot::B).id.empty();
    const bool hadSelection=listening.activeSlot().has_value();
    const auto fillSlot=[&](Slot slot,const juce::String& now,const juce::String& before){
        if (listening.device(slot).id.empty() || moved(now,before)) listening.assign(slot,device(now));
    };
    fillSlot(Slot::A,output(assignments,0),output(seen,0));
    fillSlot(Slot::B,assignments["personal_b"].toString(),seen["personal_b"].toString());
    if (!hadSelection || moved(assignments["listen_b"].toString(),seen["listen_b"].toString()))
        listening.select(bool(assignments["listen_b"]) ? Slot::B : Slot::A);
    if (!holdsDevice) listening.muted=listeningMuted;
    if (submix.audienceDevice.id.empty() || moved(output(assignments,1),output(seen,1)))
        submix.audienceDevice=device(output(assignments,1));
}

// ---- Application assignments. `held` is what the model holds now, `seen` the live rules at the last re-seed (null on the
// first call), `live` the rules today. A held app keeps its channel and is kept even when its rule is gone from the live
// set at load time (the app may just be closed); a live rule that is new or changed since `seen` wins, and a rule that
// disappeared since `seen` was removed in this session, so it goes.
using Apps=std::map<std::string,std::string>;
inline Apps seedAssignments(const Apps& held,const Apps* seen,const Apps& live) {
    Apps out=held;
    for (const auto& rule : live) {
        const auto kept=held.find(rule.first);
        if (kept==held.end()) { out[rule.first]=rule.second; continue; }
        if (seen) { const auto before=seen->find(rule.first); if (before==seen->end() || before->second!=rule.second) out[rule.first]=rule.second; }
    }
    if (seen) for (const auto& rule : *seen) if (!live.count(rule.first)) out.erase(rule.first);
    return out;
}

// ---- Live profiles: one JSON file per profile in `folder`, same format as the Save profile button writes.
inline bool safeProfileId(const std::string& id) {
    return !id.empty() && id.size()<=64 && juce::String(id).containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ ") && juce::String(id).trim()==juce::String(id);
}
struct ProfileServices {
    juce::File folder;
    std::function<juce::var()> capture;                  // Console::makeProfile
    std::function<bool(const juce::String&)> restore;    // Console::restoreProfile (validates before it changes anything)
    std::function<juce::String()> deviceProfileText;     // profile stored on the device; empty when none
    // Verified read of a saved profile by stable ID. Empty when the ID is unsafe, the file is missing, or it is too large.
    juce::String readSaved(const std::string& id) const {
        if (!safeProfileId(id)) return {};
        const auto file=fileFor(id);
        return file.existsAsFile() && file.getSize()<=profile::maxBytes ? file.loadFileAsString() : juce::String();
    }
    std::function<bool(const juce::File&)> trash=[](const juce::File& f){ return f.moveToTrash(); };
    juce::File fileFor(const std::string& id) const { return folder.getChildFile(juce::String(id)+".json"); }
};
inline bool runProfileAction(mixmodel::LiveProfilesModel::Action action,const mixmodel::LiveProfilesModel::Row& source,
                             const mixmodel::LiveProfilesModel::Row* destination,void* context) {
    using A=mixmodel::LiveProfilesModel::Action;
    auto& services=*static_cast<ProfileServices*>(context);
    if (!safeProfileId(source.id) && source.id!="device") return false;
    const bool device=source.id=="device";
    switch (action) {
        case A::Restore: {
            const auto text=device ? services.deviceProfileText() : services.readSaved(source.id);
            return text.isNotEmpty() && services.restore(text);
        }
        case A::Snapshot: {
            if (device || !services.folder.createDirectory()) return false;
            return services.capture && profile::write(services.fileFor(source.id),services.capture());
        }
        case A::Duplicate: {
            if (!destination || !safeProfileId(destination->id) || !services.folder.createDirectory()) return false;
            const auto target=services.fileFor(destination->id);
            if (target.exists()) return false;
            const auto text=device ? services.deviceProfileText() : services.readSaved(source.id);
            auto document=juce::JSON::parse(text);
            auto* object=document.getDynamicObject();
            if (!object) return false;
            object->setProperty("name",juce::String(destination->name));
            return profile::write(target,document);
        }
        case A::Rename: {
            if (device || !destination || destination->id != source.id) return false;
            auto document = juce::JSON::parse(services.readSaved(source.id));
            auto* object = document.getDynamicObject();
            if (!object) return false;
            object->setProperty("name",juce::String(destination->name));
            return profile::write(services.fileFor(source.id),document);
        }
        case A::MoveToTrash: return !device && services.trash(services.fileFor(source.id));
    }
    return false;
}

// ---- All six models plus their persistence (view.json beside the profile files).
struct MixerModels {
    mixmodel::ListeningDeviceModel listening;
    mixmodel::SubmixModel submix;
    mixmodel::StripOrder order;
    mixmodel::AssignmentsModel assignments;
    mixmodel::RoutingTableModel routing;
    mixmodel::LiveProfilesModel profiles;

    static juce::File viewFile(const juce::File& folder) { return folder.getChildFile("view.json"); }
    bool save(const juce::File& folder) const {
        if (!folder.createDirectory()) return false;
        auto* root=new juce::DynamicObject();
        root->setProperty("version",1);
        root->setProperty("listening",juce::String(listening.save()));
        root->setProperty("submix",juce::String(submix.save()));
        root->setProperty("order",juce::String(order.save()));
        root->setProperty("assignments",juce::String(assignments.save()));
        root->setProperty("routing",juce::String(routing.save()));
        root->setProperty("profiles",juce::String(profiles.save()));
        juce::TemporaryFile pending(viewFile(folder));
        const auto text=juce::JSON::toString(juce::var(root),false);
        const auto bytes=text.getNumBytesAsUTF8();
        {
            juce::FileOutputStream output(pending.getFile(),0);
            if (!output.openedOk() || !output.write(text.toRawUTF8(),bytes)) return false;
            output.flush();
            if (output.getStatus().failed()) return false;
        }
        return pending.getFile().getSize()==static_cast<juce::int64>(bytes) &&
               pending.overwriteTargetFileWithTemporary();
    }
    // All-or-nothing: a bad part leaves every model as it was.
    bool load(const juce::File& folder) {
        const auto document=juce::JSON::parse(viewFile(folder).loadFileAsString());
        if (!document.isObject() || int(document["version"])!=1) return false;
        MixerModels next;
        const auto text=[&](const char* key){ return document[key].toString().toStdString(); };
        if (!next.listening.load(text("listening")) || !next.submix.load(text("submix")) || !next.order.load(text("order")) ||
            !next.assignments.load(text("assignments")) || !next.routing.load(text("routing")) ||
            !next.profiles.load(text("profiles"))) return false;
        *this=std::move(next);
        return true;
    }
    // Rebuild the profile list from the files on disk. The selected id and the device row are kept.
    // keepMissing (start-up only): a row that view.json holds but no file backs stays in the list, so the choice is not lost.
    void rescanProfiles(const juce::File& folder,bool keepMissing=false) {
        const auto keepDevice=profiles.deviceProfile();
        const auto keepSelected=profiles.selectedId();
        mixmodel::LiveProfilesModel next;
        next.setDeviceProfile(keepDevice);
        for (const auto& file : folder.findChildFiles(juce::File::findFiles,false,"*.json")) {
            const auto id=file.getFileNameWithoutExtension().toStdString();
            if (id=="view" || !safeProfileId(id)) continue;
            const auto name=file.getSize() <= profile::maxBytes
                ? juce::JSON::parse(file.loadFileAsString())["name"].toString().trim() : juce::String();
            next.add({id,name.isEmpty()?id:name.toStdString()});
        }
        if (keepMissing) for (const auto& row : profiles.profiles()) next.add(row);   // add() refuses the ids already listed
        next.select(keepSelected);
        profiles=std::move(next);
    }
};

// ---- Display copies (never saved): a held choice that names something not present today is shown as missing.
inline constexpr const char* missingMark=" (missing)";
inline mixmodel::LiveProfilesModel markMissingProfiles(const mixmodel::LiveProfilesModel& model,const juce::File& folder) {
    mixmodel::LiveProfilesModel shown;
    shown.setDeviceProfile(model.deviceProfile());
    for (auto row : model.profiles()) {
        if (!folder.getChildFile(juce::String(row.id)+".json").existsAsFile()) row.name+=missingMark;
        shown.add(row);
    }
    shown.select(model.selectedId());
    return shown;
}
inline mixmodel::Device markIfMissing(mixmodel::Device device,bool present) {
    if (!device.id.empty() && !present) device.name+=missingMark;
    return device;
}
}
