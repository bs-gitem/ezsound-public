#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include "DataFolder.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <inspectable.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include <iterator>
#include <map>
#include <functional>
#include "mix/RouteTransaction.h"
#include "mix/AppRouteExpiredScopeCheck.h"
#include "EngineProcessNames.h"

// EZS-004 per-app to channel routing.
//
// Rules live in %APPDATA%\EZSound\assignments.json (one channel per app exe).
// Windows backup of the per-app values EZ Sound replaced: %APPDATA%\EZSound\assignments-backup.json
// Keep each process's first saved values until a verified restore of that process clears them.
//
// Windows path: the undocumented WinRT factory Windows.Media.Internal.AudioPolicyConfig
// (IID ab3d4648-... for Windows 11 21H2+, own binding, facts from EarTrumpet MIT).
// Probe result 2026-12-04 on build 22631: factory activates, Get works (tools\app_route_probe_readonly.ps1).
// If the factory does not activate, available()==false and the UI falls back to ms-settings:apps-volume.
//
// Safety:
//   - Never changes the Windows default endpoint.
//   - NEVER calls ClearAllPersistedApplicationDefaultEndpoints: it is global and would also wipe
//     the user's other per-app rules. Restore is per app only.
//   - Engine programs (ezSound, BJSound, FxSound) can never be assigned: every channel feeds the engine.
//   - Only `apply` and `restore` change Windows, and only with --confirm-route-change.
//
//   --mixer app-route-check             Offline logic test. Temp file. No Windows call.
//   --mixer app-route-rollback-check    Offline multi-process transaction fixture.
//   --mixer app-route-probe             Read only. Activates the factory and reads this process.
//   --mixer app-route-list              Read only. Rules plus the live per-app value of each app with a session.
//   --mixer app-route-assign <exe> <ch> Writes assignments.json only.
//   --mixer app-route-unassign <exe>    Writes assignments.json only.
//   --mixer app-route-apply <exe> [--pid <PID>] --confirm-route-change    Sets the per-app output for that exe.
//   --mixer app-route-restore <exe> [--pid <PID>] --confirm-route-change  Puts back the value from the backup file.
namespace ez { namespace apps {

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------- pure logic (no Windows calls)

// Channel id (ChannelLabels::ids) -> Windows render endpoint that carries it today.
// mic is a capture channel. aux1 and aux2 have no endpoint yet.
inline juce::String endpointNameFor(const juce::String& channel){
    return {};
}
inline const juce::StringArray& channelIds(){
    static const juce::StringArray v{"system","browser","music","game","chat","mic","aux1","aux2"};
    return v;
}
inline bool takesApps(const juce::String& id){
    return id=="system" || id=="browser" || id=="music" || id=="game" || id=="chat";
}
// "C:\x\MsEdge.EXE" -> "msedge.exe". Empty when the text is not an exe file name.
inline juce::String normalizeExe(const juce::String& text){
    auto name=text.trim().replaceCharacter('/','\\').fromLastOccurrenceOf("\\",false,false).toLowerCase();
    if(!name.endsWith(".exe")||name.length()<5||name.containsAnyOf("\"<>|*?:"))return {};
    return name;
}
inline bool isEngineExe(const juce::String& exe){
    return engine::isProcessorExe(exe.toWideCharPointer());
}
// nullptr when the rule may be stored.
inline const char* refusal(const juce::String& exe,const juce::String& channel){
    if(exe.isEmpty())return "Type the app's .exe name, such as msedge.exe.";
    if(!channelIds().contains(channel))return "Choose System, Browser, Music, Game, or Chat.";
    if(isEngineExe(exe) || exe=="ez-hardware-sidecar.exe")return "Choose another app. EZ Sound can't control the volume of audio processors.";
    if(!takesApps(channel))return "Choose System, Browser, Music, Game, or Chat.";
    return nullptr;
}

struct Rule { juce::String exe,channel; };

class RuleSet {
public:
    static juce::File defaultFile(){
        return ::ezs::dataFolder().getChildFile("assignments.json");
    }
    explicit RuleSet(juce::File file=defaultFile()):store(std::move(file)){load();}

    const std::vector<Rule>& list()const{return rules;}
    juce::String channelOf(const juce::String& exe)const{for(auto& r:rules)if(r.exe==exe)return r.channel;return {};}
    int skippedOnLoad()const{return skipped;}

    // Returns an empty string on success, else the reason. One channel per app: a new channel replaces the old one.
    juce::String assign(const juce::String& exeText,const juce::String& channel,bool persist=true){
        const auto exe=normalizeExe(exeText);
        if(auto* why=refusal(exe,channel))return why;
        auto updated = rules;
        const auto existing = std::find_if(updated.begin(),updated.end(),[&](const Rule& r){return r.exe==exe;});
        if (existing == updated.end()) updated.push_back({exe,channel});
        else existing->channel=channel;
        if (!commit(std::move(updated),persist)) return "Couldn't save this assignment. Try again.";
        return {};
    }
    bool unassign(const juce::String& exeText,bool persist=true){
        const auto exe=normalizeExe(exeText);
        auto updated = rules;
        updated.erase(std::remove_if(updated.begin(),updated.end(),[&](const Rule& r){return r.exe==exe;}),
                      updated.end());
        return updated.size()!=rules.size() && commit(std::move(updated),persist);
    }
    // Bad or hand-edited rows (unknown channel, engine exe, duplicate exe) are skipped, never trusted.
    void load(){
        rules.clear();skipped=0;
        if(!store.existsAsFile())return;
        const auto root=juce::JSON::parse(store.loadFileAsString());
        const auto* rows=root["rules"].getArray();
        if(rows==nullptr){skipped=-1;return;}
        for(auto& row:*rows){
            const auto exe=normalizeExe(row["exe"].toString());const auto ch=row["channel"].toString();
            if(refusal(exe,ch)!=nullptr||channelOf(exe).isNotEmpty()){++skipped;continue;}
            rules.push_back({exe,ch});
        }
    }
private:
    juce::File store;std::vector<Rule> rules;int skipped=0;
    bool commit(std::vector<Rule> updated, bool persist) {
        if (persist) {
            juce::Array<juce::var> rows;
            for (const auto& rule : updated) {
                juce::var row(new juce::DynamicObject());
                row.getDynamicObject()->setProperty("exe",rule.exe);
                row.getDynamicObject()->setProperty("channel",rule.channel);
                rows.add(row);
            }
            juce::var root(new juce::DynamicObject());
            root.getDynamicObject()->setProperty("version",1);
            root.getDynamicObject()->setProperty("rules",rows);
            if (!store.getParentDirectory().createDirectory()) return false;
            // A file that did not load may still hold the user's rules: keep a copy before saving over it.
            if (skipped == -1 && store.existsAsFile() &&
                !store.copyFileTo(store.getSiblingFile(store.getFileName()+".damaged").getNonexistentSibling())) return false;
            if (!store.replaceWithText(juce::JSON::toString(root,false))) return false;
            skipped = 0;
        }
        rules = std::move(updated);
        return true;
    }
};

inline constexpr ERole routingRoles[]{eMultimedia, eConsole};

inline bool selectsRoutingSession(DWORD pid, bool active, DWORD selected, bool restore) {
    return selected ? pid == selected && (active || restore) : active;
}

// Write-once backup of each process's routing roles before EZ Sound changed them.
// "" means "no per-app rule" (restore clears EZ Sound's rule for that app only).
// A partial record holds the originals a restore did not reach. They apply to their own process only.
class Backup {
public:
    using Expired = std::function<bool(routeTransaction::Pid, std::uint64_t)>;
    static juce::File defaultFile(){return RuleSet::defaultFile().getSiblingFile("assignments-backup.json");}
    explicit Backup(juce::File file=defaultFile(), Expired expired = {}):
        store(std::move(file)), expired(std::move(expired)) {
        if (store.exists()) root = juce::JSON::parse(store.loadFileAsString());
        else root = juce::var(new juce::DynamicObject());
    }
    bool valid() const { return root.getDynamicObject() != nullptr; }
    bool has(const juce::String& exe) const {
        return valid() && root.getDynamicObject()->hasProperty(exe);
    }
    juce::String restoreSelectionError(const juce::String& exe, routeTransaction::Pid selected) const {
        if (!has(exe)) return {};
        const auto saved = root.getDynamicObject()->getProperty(exe);
        const auto* rows = saved["roles"].getArray();
        if (!rows || isPartial(saved)) return {};
        if (!selected) return "This backup requires an explicit routing PID.";
        const auto origin = scopedOrigin(saved, readOriginals(*rows));
        if (origin.first == selected && originExpired(origin))
            return "The original routing PID expired. Verify a replacement and pass its PID explicitly. The backup is still saved.";
        return {};
    }
    bool restoreTargets(const juce::String& exe, std::vector<routeTransaction::Change>& plan,
                        routeTransaction::Pid selected = 0) const {
        if (plan.empty() || (selected && !matchesScope(plan, selected)) ||
            restoreSelectionError(exe, selected).isNotEmpty()) return false;
        bool recover = false;
        return loadTargets(exe, plan, selected, recover);
    }
    bool keepFirst(const juce::String& exe, const std::vector<routeTransaction::Change>& plan,
                   routeTransaction::Pid selected = 0) {
        if (!valid() || !matchesScope(plan, selected)) return false;
        if (!has(exe)) return save(exe, plan, selected);
        const auto saved = root.getDynamicObject()->getProperty(exe);
        if (isPartial(saved)) {
            const auto* rows = saved["roles"].getArray();
            return rows && addOriginals(exe, *rows, plan);
        }

        auto originals = plan;
        bool recover = false;
        if (!loadTargets(exe, originals, selected, recover)) return false;
        if (!recover) return true;
        // Make the new scope durable before applying. Carry forward the first saved endpoints.
        for (auto& entry : originals) entry.before = std::move(entry.target);
        return save(exe, originals, selected);
    }
    // Drops the originals that plan restored. Originals of other processes stay as a partial record.
    bool clearRestored(const juce::String& exe, const std::vector<routeTransaction::Change>& plan) {
        if (!has(exe)) return false;
        auto updated = root.clone();
        const auto kept = unrestoredRows(updated.getDynamicObject()->getProperty(exe), plan);
        if (kept.isEmpty()) updated.getDynamicObject()->removeProperty(exe);
        else updated.getDynamicObject()->setProperty(exe, partialRecord(kept));
        return commit(std::move(updated));
    }
private:
    using Process = std::pair<routeTransaction::Pid, std::uint64_t>;
    using Originals = std::map<Process, std::map<int, std::wstring>>;
    juce::File store;
    juce::var root;
    Expired expired;

    bool loadTargets(const juce::String& exe, std::vector<routeTransaction::Change>& plan,
                     routeTransaction::Pid selected, bool& recover) const {
        if (!valid() || !matchesScope(plan, selected)) return false;
        const auto saved = root.getDynamicObject()->getProperty(exe);
        const bool partial = isPartial(saved);
        const bool scoped = saved.getDynamicObject() != nullptr && !partial;
        if (!scoped && !partial && selected) return false;
        if (saved.isString()) {
            // Legacy backups stored multimedia alone and restored it to both roles.
            for (auto& entry : plan) entry.target = saved.toString().toWideCharPointer();
            return true;
        }
        const auto* rows = scoped || partial ? saved["roles"].getArray() : saved.getArray();
        if (!rows) return false;
        const auto originals = readOriginals(*rows);
        if (originals.empty()) return false;
        const auto origin = scopedOrigin(saved, originals);
        if (scoped && !origin.first) return false;
        recover = originExpired(origin);
        if (scoped && !recover && selected != origin.first) return false;
        const auto& common = originals.begin()->second;
        const bool shareOriginal = !partial && sharesOneOriginal(originals);
        for (auto& entry : plan) {
            const auto known = originals.find({entry.pid, entry.instance});
            if (known == originals.end() && (!shareOriginal || (scoped && !recover))) return false;
            const auto& values = known == originals.end() ? common : known->second;
            const auto value = values.find(entry.role);
            if (value == values.end()) return false;
            entry.target = value->second;
        }
        return true;
    }
    bool originExpired(const Process& origin) const {
        return origin.first && expired && expired(origin.first, origin.second);
    }

    static bool isPartial(const juce::var& saved) { return bool(saved["partial"]); }
    static bool sharesOneOriginal(const Originals& originals) {
        return std::all_of(originals.begin(), originals.end(), [&](const auto& item) {
            return item.second == originals.begin()->second;
        });
    }
    static Process processOf(const juce::var& row) {
        return {static_cast<routeTransaction::Pid>(static_cast<juce::int64>(row["pid"])),
                static_cast<std::uint64_t>(static_cast<juce::int64>(row["instance"]))};
    }
    static juce::var originalRow(const routeTransaction::Change& entry) {
        juce::var row(new juce::DynamicObject());
        row.getDynamicObject()->setProperty("pid", static_cast<juce::int64>(entry.pid));
        row.getDynamicObject()->setProperty("instance", static_cast<juce::int64>(entry.instance));
        row.getDynamicObject()->setProperty("role", entry.role);
        row.getDynamicObject()->setProperty("endpoint", juce::String(entry.before.c_str()));
        return row;
    }
    static juce::var partialRecord(const juce::Array<juce::var>& rows) {
        juce::var record(new juce::DynamicObject());
        record.getDynamicObject()->setProperty("partial", true);
        record.getDynamicObject()->setProperty("roles", rows);
        return record;
    }
    // The saved rows a restore of plan leaves behind. None for a one-process (scoped) record or a legacy string.
    // A live process without an active session is outside plan and keeps its rows. An ended process needs none.
    juce::Array<juce::var> unrestoredRows(const juce::var& saved,
                                          const std::vector<routeTransaction::Change>& plan) const {
        const bool partial = isPartial(saved);
        if (saved.getDynamicObject() && !partial) return {};
        const auto* rows = partial ? saved["roles"].getArray() : saved.getArray();
        if (!rows) return {};
        juce::Array<juce::var> kept;
        for (const auto& row : *rows) {
            const auto process = processOf(row);
            const bool restored = std::any_of(plan.begin(), plan.end(), [&](const auto& entry) {
                return Process{entry.pid, entry.instance} == process;
            });
            if (!restored && !originExpired(process)) kept.add(row);
        }
        return kept;
    }
    // Records each process of plan that has no saved original yet. Saved originals are never replaced.
    bool addOriginals(const juce::String& exe, juce::Array<juce::var> rows,
                      const std::vector<routeTransaction::Change>& plan) {
        const auto known = readOriginals(rows);
        if (known.empty()) return false;
        for (const auto& entry : plan)
            if (!known.count({entry.pid, entry.instance})) rows.add(originalRow(entry));
        auto updated = root.clone();
        updated.getDynamicObject()->setProperty(exe, partialRecord(rows));
        return commit(std::move(updated));
    }

    static Process scopedOrigin(const juce::var& saved, const Originals& originals) {
        const auto scope = saved["selected_pid"];
        if (!(scope.isInt() || scope.isInt64()) || originals.size() != 1) return {};
        const auto& origin = originals.begin()->first;
        return static_cast<juce::int64>(scope) == origin.first ? origin : Process{};
    }

    static Originals readOriginals(const juce::Array<juce::var>& rows) {
        Originals originals;
        for (const auto& row : rows) {
            const auto pid = row["pid"];
            const auto instance = row["instance"];
            const auto role = row["role"];
            const auto endpoint = row["endpoint"];
            const auto pidNumber = static_cast<juce::int64>(pid);
            const auto instanceNumber = static_cast<juce::int64>(instance);
            const int roleNumber = int(role);
            if (!(pid.isInt() || pid.isInt64()) || pidNumber <= 0 || pidNumber > MAXDWORD ||
                !(instance.isInt() || instance.isInt64()) || instanceNumber <= 0 ||
                !role.isInt() || (roleNumber != eMultimedia && roleNumber != eConsole) ||
                !endpoint.isString()) return {};
            auto& values = originals[{static_cast<routeTransaction::Pid>(pidNumber),
                                      static_cast<std::uint64_t>(instanceNumber)}];
            if (!values.emplace(roleNumber, endpoint.toString().toWideCharPointer()).second) return {};
        }
        for (const auto& item : originals)
            if (item.second.size() != std::size(routingRoles)) return {};
        return originals;
    }
    bool save(const juce::String& exe, const std::vector<routeTransaction::Change>& plan,
              routeTransaction::Pid selected) {
        juce::Array<juce::var> rows;
        for (const auto& entry : plan) rows.add(originalRow(entry));
        auto updated = root.clone();
        juce::var record(rows);
        if (selected) {
            record = juce::var(new juce::DynamicObject());
            record.getDynamicObject()->setProperty("selected_pid", static_cast<juce::int64>(selected));
            record.getDynamicObject()->setProperty("roles", rows);
        }
        updated.getDynamicObject()->setProperty(exe, record);
        return commit(std::move(updated));
    }
    static bool matchesScope(const std::vector<routeTransaction::Change>& plan, routeTransaction::Pid selected) {
        return !selected || (plan.size() == std::size(routingRoles) &&
            std::all_of(plan.begin(), plan.end(), [selected](const auto& entry) { return entry.pid == selected; }));
    }

    bool commit(juce::var updated) {
        if (!store.getParentDirectory().createDirectory() ||
            !store.replaceWithText(juce::JSON::toString(updated, false))) return false;
        root = std::move(updated);
        return true;
    }
};

// The per-app policy stores device interface paths, not plain endpoint ids.
constexpr const wchar_t* kMmdevToken=L"\\\\?\\SWD#MMDEVAPI#";
constexpr const wchar_t* kRenderInterface=L"#{e6327cad-dcec-4949-ae8a-991e976a79d2}";
inline std::wstring toPolicyId(const std::wstring& endpointId){
    return endpointId.empty()?std::wstring():std::wstring(kMmdevToken)+endpointId+kRenderInterface;
}
inline std::wstring fromPolicyId(std::wstring id){
    const std::wstring token(kMmdevToken),tail(kRenderInterface);
    if(id.rfind(token,0)==0)id.erase(0,token.size());
    if(id.size()>=tail.size()&&id.compare(id.size()-tail.size(),tail.size(),tail)==0)id.erase(id.size()-tail.size());
    return id;
}

// Offline proof for policy-check and app-route-check. Temp files only. No Windows audio call.
template<class Expect>
inline void routerCheck(Expect&& expect){
    // Positive control: the refusal rule really refuses something, so the cases below can fail.
    expect(refusal("ezsound.exe","game")!=nullptr,"app-route control: ezSound.exe -> Game is refused");
    expect(refusal("msedge.exe","music")==nullptr,"app-route control: msedge.exe -> Music is allowed");
    for(auto* ch:{"system","browser","music","game","chat"}){
        expect(refusal("bjsound.exe",ch)!=nullptr,"BJSound.exe is refused on every channel");
        expect(refusal("fxsound.exe",ch)!=nullptr,"FxSound.exe is refused on every channel");
    }
    expect(refusal("msedge.exe","mic")!=nullptr,"an app cannot output into the Mic channel");
    expect(refusal("msedge.exe","aux2")!=nullptr,"a channel without an endpoint is refused");
    expect(refusal("msedge.exe","stream")!=nullptr,"an unknown channel is refused");
    expect(normalizeExe("C:\\Program Files\\Microsoft\\Edge\\MSEDGE.EXE")=="msedge.exe","exe paths are reduced to the file name");
    expect(normalizeExe("C:/Apps/EZSound.exe")=="ezsound.exe" && refusal(normalizeExe("C:/Apps/EZSound.exe"),"game")!=nullptr,
           "a full path to the engine is still refused");
    expect(normalizeExe("msedge").isEmpty() && normalizeExe("").isEmpty(),"text that is not an exe is refused");
    const std::wstring ep=L"{0.0.0.00000000}.{27bb0fa3-d783-4f46-ad9e-633e3e4c938b}";
    expect(fromPolicyId(toPolicyId(ep))==ep,"endpoint id survives the policy path round trip");
    expect(toPolicyId(L"").empty(),"an empty endpoint maps to the clear value");

    auto tmp=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ezsound-assignments-check.json");
    auto bak=tmp.getSiblingFile("ezsound-assignments-backup-check.json");
    tmp.deleteFile();bak.deleteFile();
    {
        RuleSet r(tmp);
        expect(r.list().empty(),"rules start empty (EZ Sound assigns nothing on its own)");
        expect(r.assign("ezSound.exe","game").isNotEmpty() &&
               r.assign("FxSound.exe","game").isNotEmpty() &&
               r.assign("BJSound.exe","game").isNotEmpty() && !tmp.existsAsFile(),
               "refused audio processor rules save nothing");
        expect(engine::isProcessorExe(L"fxsound.exe",false) && engine::isProcessorExe(L"bjsound.exe",false) &&
               engine::isProcessorExe(L"ezsound.exe") && !engine::isProcessorExe(L"ezSound.exe",false) &&
               !engine::isProcessorExe(L"msedge.exe"),
               "audio processors are known by name; the current product only on request");
        expect(r.assign("msedge.exe","music").isEmpty(),"msedge.exe -> Music is stored");
        expect(r.assign("Discord.exe","chat").isEmpty(),"Discord.exe -> Chat is stored");
        expect(r.assign("MSEDGE.EXE","browser").isEmpty() && r.list().size()==2 && r.channelOf("msedge.exe")=="browser",
               "conflict: a second channel for the same app replaces the first");
        expect(r.assign("msedge.exe","music").isEmpty(),"move back to Music");
    }
    {
        RuleSet again(tmp);
        expect(again.list().size()==2 && again.channelOf("msedge.exe")=="music" && again.channelOf("discord.exe")=="chat","rules survive a reload");
        expect(again.unassign("discord.exe") && !again.unassign("discord.exe"),"unassign removes once");
        RuleSet third(tmp);
        expect(third.list().size()==1,"unassign is saved");
        tmp.replaceWithText(R"({"version":1,"rules":[{"exe":"ezSound.exe","channel":"game"},{"exe":"msedge.exe","channel":"music"},)"
                            R"({"exe":"msedge.exe","channel":"game"},{"exe":"obs64.exe","channel":"nowhere"}]})");
        RuleSet edited(tmp);
        expect(edited.list().size()==1 && edited.channelOf("msedge.exe")=="music" && edited.skippedOnLoad()==3,
               "hand-edited assignments.json: engine row, duplicate and unknown channel are skipped");
        tmp.replaceWithText("not json");
        RuleSet broken(tmp);
        expect(broken.list().empty() && broken.skippedOnLoad()==-1,"bad assignments.json falls back to no rules");
        const auto kept=tmp.getSiblingFile(tmp.getFileName()+".damaged");
        kept.deleteFile();
        expect(broken.assign("msedge.exe","music").isEmpty() && kept.loadFileAsString()=="not json",
               "saving over a file that did not load keeps a copy of it");
        kept.deleteFile();
    }
    {
        Backup b(bak);
        std::vector<routeTransaction::Change> first{
            {21, 101, eConsole, L"", L"target"}, {21, 101, eMultimedia, L"music", L"target"},
            {52, 102, eConsole, L"game", L"target"}, {52, 102, eMultimedia, L"browser", L"target"}};
        auto later = first;
        for (auto& entry : later) entry.before = L"changed-later";
        expect(b.keepFirst("msedge.exe", first) && b.keepFirst("msedge.exe", later), "backup writes");
        Backup again(bak);
        expect(again.restoreTargets("msedge.exe", later) &&
               std::equal(first.begin(), first.end(), later.begin(), [](const auto& x, const auto& y) {
                   return x.before == y.target;
               }), "backup preserves each process's first value for both roles");
        later[0].instance = later[1].instance = 103;
        expect(!again.restoreTargets("msedge.exe", later), "divergent backup refuses a replacement process");
        auto surviving = first;
        surviving.resize(2);
        expect(again.restoreTargets("msedge.exe",surviving) &&
               surviving[0].target==first[0].before && surviving[1].target==first[1].before,
               "surviving verified process retains its exact two original roles");
        expect(again.keepFirst("obs64.exe",first) && again.clearRestored("msedge.exe",surviving),
               "clear only the restored process");
        Backup partial(bak);
        std::vector<routeTransaction::Change> other(first.begin()+2, first.end());
        auto returned = surviving;
        expect(partial.has("msedge.exe") && partial.has("obs64.exe") && !partial.restoreTargets("msedge.exe", returned),
               "a partial restore keeps pid 52's originals and applies them to no other process");
        expect(partial.restoreTargets("msedge.exe", other, 52) &&
               other[0].target==first[2].before && other[1].target==first[3].before,
               "kept originals restore their own process");
        std::vector<routeTransaction::Change> fresh{
            {31, 104, eConsole, L"chat", L"target"}, {31, 104, eMultimedia, L"system", L"target"}};
        expect(partial.keepFirst("msedge.exe", fresh) && partial.restoreTargets("msedge.exe", fresh) &&
               fresh[0].target==L"chat" && fresh[1].target==L"system",
               "a later apply records new originals beside the kept ones");
        expect(partial.clearRestored("msedge.exe", fresh) && partial.has("msedge.exe") &&
               partial.clearRestored("msedge.exe", other) && !partial.has("msedge.exe"),
               "the backup goes when its last process is restored");
        Backup afterRestore(bak);
        expect(!afterRestore.has("msedge.exe") && afterRestore.has("obs64.exe") &&
               afterRestore.keepFirst("msedge.exe",later),
               "verified restore clears its backup and a new apply records new originals");
        expect(selectsRoutingSession(21, true, 21, false) &&
               !selectsRoutingSession(52, true, 21, false) &&
               !selectsRoutingSession(21, false, 21, false) &&
               selectsRoutingSession(21, false, 21, true), "single-PID apply and undo selection");
        expect(afterRestore.clearRestored("msedge.exe", later), "clear broad backup before scoped apply");
        expect(afterRestore.keepFirst("msedge.exe", surviving, 21), "save one PID and both roles");
        Backup scoped(bak);
        expect(scoped.restoreTargets("msedge.exe", surviving, 21)
               && surviving[0].target == first[0].before && surviving[1].target == first[1].before,
               "scoped undo loads only the chosen process");
        expect(!scoped.restoreTargets("msedge.exe", first) &&
               !scoped.restoreTargets("msedge.exe", first, 52), "reject a different undo scope");
        surviving[0].instance = surviving[1].instance = 599;
        expect(!scoped.restoreTargets("msedge.exe", surviving, 21), "scoped undo rejects a reused PID");
        expect(bak.replaceWithText(R"({"msedge.exe":""})"), "legacy fixture written");
        Backup legacy(bak);
        expect(legacy.restoreTargets("msedge.exe", later) &&
               std::all_of(later.begin(), later.end(), [](const auto& entry) { return entry.target.empty(); }),
               "legacy string is restored to both roles");
    }
    {
        // A file where the parent directory should be makes persistence fail
        // without requiring changes to ACLs or a real Windows route.
        const auto impossible=tmp.getChildFile("assignments.json");
        RuleSet rules(impossible);
        expect(rules.assign("msedge.exe","browser",false).isEmpty(),"in-memory route fixture");
        expect(rules.assign("msedge.exe","music").isNotEmpty() && rules.channelOf("msedge.exe")=="browser",
               "failed route save preserves the previous in-memory rule");
        expect(!rules.unassign("msedge.exe") && rules.channelOf("msedge.exe")=="browser",
               "failed route removal preserves the previous in-memory rule");
    }
    for (const bool ended : {false, true}) {
        bak.deleteFile();
        Backup same(bak, [ended](routeTransaction::Pid pid, std::uint64_t) { return ended && pid == 52; });
        const std::vector<routeTransaction::Change> active{
            {21, 101, eConsole, L"music", L"game"}, {21, 101, eMultimedia, L"music", L"game"}};
        const std::vector<routeTransaction::Change> idle{
            {52, 102, eConsole, L"music", L"game"}, {52, 102, eMultimedia, L"music", L"game"}};
        auto both = active;
        both.insert(both.end(), idle.begin(), idle.end());
        auto undo = idle;
        expect(same.keepFirst("msedge.exe", both) && same.clearRestored("msedge.exe", active) &&
               same.has("msedge.exe") != ended,
               "equal originals: an idle live process keeps its rows, an ended process does not");
        expect(ended || (same.restoreTargets("msedge.exe", undo) && undo[0].target==L"music" && undo[1].target==L"music"),
               "equal originals: the idle process can still be restored");
    }
    tmp.deleteFile();bak.deleteFile();
}

// ---------------------------------------------------------------- Windows adapter

// Own binding of the undocumented interface. 19 unknown slots, then Set, Get, ClearAll.
struct IAudioPolicyConfigFactory21H2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE u01()=0; virtual HRESULT STDMETHODCALLTYPE u02()=0; virtual HRESULT STDMETHODCALLTYPE u03()=0;
    virtual HRESULT STDMETHODCALLTYPE u04()=0; virtual HRESULT STDMETHODCALLTYPE u05()=0; virtual HRESULT STDMETHODCALLTYPE u06()=0;
    virtual HRESULT STDMETHODCALLTYPE u07()=0; virtual HRESULT STDMETHODCALLTYPE u08()=0; virtual HRESULT STDMETHODCALLTYPE u09()=0;
    virtual HRESULT STDMETHODCALLTYPE u10()=0; virtual HRESULT STDMETHODCALLTYPE u11()=0; virtual HRESULT STDMETHODCALLTYPE u12()=0;
    virtual HRESULT STDMETHODCALLTYPE u13()=0; virtual HRESULT STDMETHODCALLTYPE u14()=0; virtual HRESULT STDMETHODCALLTYPE u15()=0;
    virtual HRESULT STDMETHODCALLTYPE u16()=0; virtual HRESULT STDMETHODCALLTYPE u17()=0; virtual HRESULT STDMETHODCALLTYPE u18()=0;
    virtual HRESULT STDMETHODCALLTYPE u19()=0;
    virtual HRESULT STDMETHODCALLTYPE SetPersistedDefaultAudioEndpoint(UINT32 pid,EDataFlow flow,ERole role,HSTRING deviceId)=0;
    virtual HRESULT STDMETHODCALLTYPE GetPersistedDefaultAudioEndpoint(UINT32 pid,EDataFlow flow,ERole role,HSTRING* deviceId)=0;
    virtual HRESULT STDMETHODCALLTYPE ClearAll_NeverCalled()=0; // global wipe: EZ Sound never calls it
};

// Loads combase at run time so a missing export means "unavailable", not a crash or a link change.
class PolicyConfig {
public:
    static constexpr HRESULT kNoSession=E_INVALIDARG; // the process has no audio session known to the policy
    PolicyConfig(){
        const HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);comInit=SUCCEEDED(init);
        lib=LoadLibraryW(L"combase.dll");if(!lib){activation=HRESULT_FROM_WIN32(GetLastError());return;}
        getFactory=reinterpret_cast<GetFactoryFn>(GetProcAddress(lib,"RoGetActivationFactory"));
        createStr=reinterpret_cast<CreateFn>(GetProcAddress(lib,"WindowsCreateString"));
        deleteStr=reinterpret_cast<DeleteFn>(GetProcAddress(lib,"WindowsDeleteString"));
        rawStr=reinterpret_cast<RawFn>(GetProcAddress(lib,"WindowsGetStringRawBuffer"));
        if(!getFactory||!createStr||!deleteStr||!rawStr){activation=E_NOINTERFACE;return;}
        static const wchar_t cls[]=L"Windows.Media.Internal.AudioPolicyConfig";
        static const IID iid={0xab3d4648,0xe242,0x459f,{0xb0,0x2f,0x54,0x1c,0x70,0x30,0x63,0x24}};
        HSTRING h=nullptr;activation=createStr(cls,UINT32(wcslen(cls)),&h);
        if(SUCCEEDED(activation)){activation=getFactory(h,iid,reinterpret_cast<void**>(factory.GetAddressOf()));deleteStr(h);}
    }
    ~PolicyConfig(){factory.Reset();if(lib)FreeLibrary(lib);if(comInit)CoUninitialize();}
    bool available()const{return SUCCEEDED(activation)&&factory;}
    HRESULT activationResult()const{return activation;}

    // Read only. Returns the plain endpoint id ("" = no per-app rule).
    HRESULT get(DWORD pid,std::wstring& endpointId,ERole role=eMultimedia){
        endpointId.clear();if(!available())return E_NOINTERFACE;
        HSTRING h=nullptr;const HRESULT hr=factory->GetPersistedDefaultAudioEndpoint(pid,eRender,role,&h);
        if(SUCCEEDED(hr)&&h){UINT32 n=0;const wchar_t* p=rawStr(h,&n);endpointId=fromPolicyId(std::wstring(p,n));}
        if(h)deleteStr(h);
        return hr;
    }
    // CHANGES WINDOWS. An empty endpoint clears this app's rule for the supplied role.
    HRESULT set(DWORD pid,ERole role,const std::wstring& endpointId){
        if(!available())return E_NOINTERFACE;
        const auto path=toPolicyId(endpointId);HSTRING h=nullptr;
        if(!path.empty()){const HRESULT c=createStr(path.c_str(),UINT32(path.size()),&h);if(FAILED(c))return c;}
        const HRESULT hr=factory->SetPersistedDefaultAudioEndpoint(pid,eRender,role,h);
        if(h)deleteStr(h);
        return hr;
    }
private:
    using GetFactoryFn=HRESULT(WINAPI*)(HSTRING,REFIID,void**);
    using CreateFn=HRESULT(WINAPI*)(PCNZWCH,UINT32,HSTRING*);
    using DeleteFn=HRESULT(WINAPI*)(HSTRING);
    using RawFn=PCWSTR(WINAPI*)(HSTRING,UINT32*);
    bool comInit=false;HMODULE lib=nullptr;HRESULT activation=E_FAIL;
    GetFactoryFn getFactory=nullptr;CreateFn createStr=nullptr;DeleteFn deleteStr=nullptr;RawFn rawStr=nullptr;
    ComPtr<IAudioPolicyConfigFactory21H2> factory;
};

struct ProcessIdentity {
    juce::String exe;
    std::uint64_t instance = 0;
    juce::String path;
};
inline ProcessIdentity identityOf(HANDLE process){
    if (!process) return {};
    wchar_t path[MAX_PATH*2]{};DWORD n=DWORD(std::size(path));
    if (!QueryFullProcessImageNameW(process,0,path,&n)) return {};
    FILETIME created{}, exited{}, kernel{}, user{};
    auto exe = normalizeExe(juce::String(path));
    if (!GetProcessTimes(process,&created,&exited,&kernel,&user) ||
        WaitForSingleObject(process,0) != WAIT_TIMEOUT) return {exe, 0};
    return {exe, (std::uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime, juce::String(path)};
}
using ProcessHandle = std::unique_ptr<void, decltype(&CloseHandle)>;
inline ProcessHandle openRoutingProcess(DWORD pid) {
    return ProcessHandle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,FALSE,pid),CloseHandle);
}
inline bool routingProcessExpired(routeTransaction::Pid pid, std::uint64_t instance) {
    const auto process = openRoutingProcess(pid);
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    if (WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0) return true;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) return false;
    const auto observed = (std::uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    return observed != instance;
}
struct SessionApp {
    DWORD pid;
    juce::String exe;
    std::wstring endpointId, endpointName;
    std::uint64_t instance;
    bool active;
};
struct RenderEndpoint { std::wstring id,name; };

// Read only: active render endpoints and every process with an audio session on them.
inline void scan(std::vector<RenderEndpoint>& endpoints,std::vector<SessionApp>& apps){
    ComPtr<IMMDeviceEnumerator> mm;ComPtr<IMMDeviceCollection> all;UINT count=0;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&mm))))return;
    if(FAILED(mm->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&all))||FAILED(all->GetCount(&count)))return;
    for(UINT i=0;i<count;++i){
        ComPtr<IMMDevice> d;ComPtr<IPropertyStore> props;LPWSTR id=nullptr;PROPVARIANT name;PropVariantInit(&name);
        if(FAILED(all->Item(i,&d))||FAILED(d->GetId(&id)))continue;
        RenderEndpoint e;e.id=id;CoTaskMemFree(id);
        if(SUCCEEDED(d->OpenPropertyStore(STGM_READ,&props))&&SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&name))&&name.vt==VT_LPWSTR)e.name=name.pwszVal;
        PropVariantClear(&name);endpoints.push_back(e);
        ComPtr<IAudioSessionManager2> mgr;ComPtr<IAudioSessionEnumerator> sessions;int n=0;
        if(FAILED(d->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(mgr.GetAddressOf()))))continue;
        if(FAILED(mgr->GetSessionEnumerator(&sessions))||FAILED(sessions->GetCount(&n)))continue;
        for(int k=0;k<n;++k){
            ComPtr<IAudioSessionControl> c;ComPtr<IAudioSessionControl2> c2;DWORD pid=0;
            if(FAILED(sessions->GetSession(k,&c))||FAILED(c.As(&c2))||FAILED(c2->GetProcessId(&pid))||pid==0)continue;
            AudioSessionState state{};
            const bool active = SUCCEEDED(c->GetState(&state)) && state == AudioSessionStateActive;
            const auto process = openRoutingProcess(pid);
            const auto identity = identityOf(process.get());
            apps.push_back({pid,identity.exe,e.id,e.name,identity.instance,active});
        }
    }
}
inline const RenderEndpoint* endpointFor(const std::vector<RenderEndpoint>& endpoints,const juce::String& channel){
    const auto want=endpointNameFor(channel);const RenderEndpoint* hit=nullptr;
    for(auto& e:endpoints)if(want.isNotEmpty()&&juce::String(e.name.c_str())==want){if(hit)return nullptr;hit=&e;}
    return hit;
}

// ---------------------------------------------------------------- command line

inline int emit(const juce::var& result){
    auto message=juce::JSON::toString(result,false)+"\n";DWORD written=0;
    if(!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),message.toRawUTF8(),DWORD(message.getNumBytesAsUTF8()),&written,nullptr))return 3;
    return bool(result["ok"])?0:2;
}
inline juce::String hex(HRESULT hr){return "0x"+juce::String::toHexString(int(hr)).paddedLeft('0',8).toUpperCase();}
inline juce::var obj(){return juce::var(new juce::DynamicObject());}

inline int command(juce::StringArray args){
    const juce::String op=args[0];
    if(op=="app-route-rollback-check" && args.size()==1) return routeTransaction::check();
    if(op=="app-route-expired-scope-check" && args.size()==1) {
        if (ezs::refusesWithoutRedirect(op)) return 2;
        return appRouteExpiredScopeCheck<Backup>(ezs::dataFolder());
    }
    if(op=="app-route-check"){
        bool ok=true;auto expect=[&](bool c,const char* what){if(!c){ok=false;std::fprintf(stderr,"app-route-check FAIL: %s\n",what);}};
        routerCheck(expect);
        if (ok) std::puts("PASS app-route-check: normalization, fixture rules and backup");
        return ok?0:2;
    }
    auto result=obj();auto* r=result.getDynamicObject();r->setProperty("operation","app-route."+op.fromFirstOccurrenceOf("app-route-",false,false));
    r->setProperty("ok",false);r->setProperty("changes_windows_default",false);
    const bool go=args.contains("--confirm-route-change");args.removeString("--confirm-route-change");

    const bool assign = op == "app-route-assign" && args.size() == 3;
    const bool unassign = op == "app-route-unassign" && args.size() == 2;
    if (assign || unassign) {
        r->setProperty("changes_windows",false);
        juce::InterProcessLock routeLock("EZSound-per-app-routing-v2");
        if (!routeLock.enter(3000)) {
            r->setProperty("error","Another EZ Sound routing command holds the assignments lock.");
            return emit(result);
        }
        RuleSet rules;
        if (assign) {
            const auto error=rules.assign(args[1],args[2]);
            if (error.isNotEmpty()) r->setProperty("error",error);
            else {
                r->setProperty("exe",normalizeExe(args[1]));
                r->setProperty("channel",args[2]);
                r->setProperty("ok",true);
            }
        } else {
            const auto removed=rules.unassign(args[1]);
            r->setProperty("ok",removed);
            if (!removed) r->setProperty("error","No matching rule could be removed.");
        }
        return emit(result);
    }

    const bool changingPolicy = op == "app-route-apply" || op == "app-route-restore";
    routeTransaction::Pid selected = 0;
    if (changingPolicy) {
        if (args.size() == 4 && args[2] == "--pid" && args[3].isNotEmpty() &&
            args[3].length() <= 10 && args[3].containsOnly("0123456789")) {
            const auto pid = args[3].getLargeIntValue();
            if (pid > 0 && pid <= MAXDWORD) selected = static_cast<routeTransaction::Pid>(pid);
        }
        if (args.size() != 2 && !selected) {
            r->setProperty("error", "Give one positive Windows process ID after --pid.");
            return emit(result);
        }
        if (!go) {
            r->setProperty("error", "Changes a Windows per-app setting. Needs --confirm-route-change.");
            if (selected) r->setProperty("selected_pid", static_cast<juce::int64>(selected));
            return emit(result);
        }
    }
    PolicyConfig policy;
    r->setProperty("available",policy.available());r->setProperty("factory",hex(policy.activationResult()));
    if(!policy.available())r->setProperty("fallback","ms-settings:apps-volume");

    if(op=="app-route-probe"&&args.size()==1){
        std::wstring id;const HRESULT hr=policy.get(GetCurrentProcessId(),id);
        r->setProperty("read_only",true);r->setProperty("self_get",hex(hr));
        r->setProperty("ok",policy.available()&&(SUCCEEDED(hr)||hr==PolicyConfig::kNoSession));
        return emit(result);
    }
    std::vector<RenderEndpoint> endpoints;std::vector<SessionApp> apps;scan(endpoints,apps);
    if(op=="app-route-list"&&args.size()==1){
        RuleSet rules;juce::Array<juce::var> rows,live;
        for(auto& x:rules.list()){auto row=obj();row.getDynamicObject()->setProperty("exe",x.exe);row.getDynamicObject()->setProperty("channel",x.channel);rows.add(row);}
        for(auto& a:apps){
            std::wstring per;const HRESULT hr=policy.get(a.pid,per);juce::String perName;
            for(auto& e:endpoints)if(e.id==per)perName=e.name.c_str();
            auto row=obj();auto* o=row.getDynamicObject();
            o->setProperty("exe",a.exe);o->setProperty("pid",int(a.pid));o->setProperty("session_on",juce::String(a.endpointName.c_str()));
            o->setProperty("per_app_rule",perName.isNotEmpty()?perName:juce::String(per.c_str()));o->setProperty("get",hex(hr));
            o->setProperty("assigned_channel",rules.channelOf(a.exe));live.add(row);
        }
        r->setProperty("read_only",true);r->setProperty("rules",rows);r->setProperty("sessions",live);
        r->setProperty("rules_skipped",rules.skippedOnLoad());r->setProperty("ok",true);
        return emit(result);
    }
    if(changingPolicy){
        const auto exe=normalizeExe(args[1]);r->setProperty("exe",exe);
        if (selected) r->setProperty("selected_pid", static_cast<juce::int64>(selected));
        if(!policy.available()){r->setProperty("error","Per-app routing is unavailable on this Windows build. Use the fallback.");return emit(result);}
        const auto fail = [&](const juce::String& error) {
            r->setProperty("error", error);
            return emit(result);
        };
        if(auto* why=refusal(exe,"game")) return fail(why);
        juce::InterProcessLock routeLock("EZSound-per-app-routing-v2");
        if (!routeLock.enter(3000)) return fail("Another EZ Sound routing command holds the backup lock.");
        Backup backup(Backup::defaultFile(), routingProcessExpired);
        if (!backup.valid()) return fail("The per-app backup file is unreadable.");
        const bool restoring = op == "app-route-restore";
        if (restoring && !backup.has(exe)) return fail("No backup for this app.");
        if (restoring) {
            const auto error = backup.restoreSelectionError(exe, selected);
            if (error.isNotEmpty()) return fail(error);
        }
        std::vector<routeTransaction::Pid> matches;
        std::map<routeTransaction::Pid,std::uint64_t> instances;
        for (const auto& app : apps)
            if (app.exe == exe && selectsRoutingSession(app.pid, app.active, selected, restoring)) {
                const auto inserted = instances.emplace(app.pid, app.instance);
                if (!app.instance || inserted.first->second != app.instance)
                    return fail("A matching process instance could not be verified.");
                matches.push_back(app.pid);
            }
        if (matches.empty() && selected && restoring) {
            // Undo can run while the original process is alive but has no render session.
            const auto process = openRoutingProcess(selected);
            const auto identity = identityOf(process.get());
            if (identity.exe == exe && identity.instance) {
                matches.push_back(selected);
                instances.emplace(selected, identity.instance);
            }
        }
        const auto pids = routeTransaction::unique(matches);
        if (pids.empty()) return fail(restoring
            ? "No matching process with a usable audio route was found. The backup is still saved."
            : "No matching process with a usable audio route was found.");
        std::map<routeTransaction::Pid,ProcessHandle> processes;
        for (const auto pid : pids) processes.emplace(pid, openRoutingProcess(pid));
        const auto matchesProcess = [&](const routeTransaction::Change& entry) {
            const auto identity = identityOf(processes.at(entry.pid).get());
            return identity.exe == exe && identity.instance == entry.instance;
        };
        HRESULT status = S_OK;
        const auto read = [&](const routeTransaction::Change& entry, std::wstring& value) {
            if (!matchesProcess(entry)) {
                status = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
                return false;
            }
            status = policy.get(entry.pid,value,static_cast<ERole>(entry.role));
            return SUCCEEDED(status);
        };
        const auto write = [&](const routeTransaction::Change& entry, const std::wstring& value) {
            return matchesProcess(entry) && SUCCEEDED(policy.set(entry.pid,static_cast<ERole>(entry.role),value));
        };
        std::vector<routeTransaction::Change> plan;
        for (const auto pid : pids)
            for (const auto role : routingRoles) {
                plan.push_back({pid,instances.at(pid),role,{},{}});
                if (!read(plan.back(),plan.back().before))
                    return fail("Could not read both per-app routing roles for PID " +
                                juce::String(static_cast<juce::int64>(pid)) + " (" + hex(status) + ").");
            }
        r->setProperty("process_count",static_cast<int>(pids.size()));
        r->setProperty("before",juce::String(plan.front().before.c_str()));
        std::wstring target;
        if(op=="app-route-apply"){
            RuleSet rules;const auto ch=rules.channelOf(exe);
            if(ch.isEmpty()){r->setProperty("error","No rule for this app. Run app-route-assign first.");return emit(result);}
            const auto* ep=endpointFor(endpoints,ch);
            if(!ep){r->setProperty("error","Channel playback endpoints are unavailable in this edition.");return emit(result);}
            if(!backup.keepFirst(exe,plan,selected)) return fail("Could not preserve the original routing roles for these processes.");
            target=ep->id;r->setProperty("channel",ch);r->setProperty("endpoint",juce::String(ep->name.c_str()));
            for (auto& entry : plan) entry.target = target;
        }else{
            if(!backup.restoreTargets(exe,plan,selected))
                return fail("The saved routing roles are invalid or ambiguous for the current process instances.");
        }
        const auto transaction = routeTransaction::apply(plan,read,write);
        r->setProperty("changes_windows",transaction.wrote && (transaction.succeeded || !transaction.rollbackComplete));
        r->setProperty("writes_attempted",transaction.wrote);
        r->setProperty("rollback_verified",!transaction.succeeded && transaction.wrote && transaction.rollbackComplete);
        r->setProperty("ok",transaction.succeeded);
        if (transaction.succeeded) r->setProperty("after",juce::String(plan.front().target.c_str()));
        else if (!transaction.wrote) r->setProperty("error","Routing changed during preflight. No write was attempted.");
        else if (transaction.rollbackComplete) r->setProperty("error","Routing verification failed. The previous values were restored.");
        else r->setProperty("error","Routing verification failed and the previous values could not all be verified.");
        const bool restored = op == "app-route-restore" && transaction.succeeded;
        const bool cleared = restored && backup.clearRestored(exe, plan);
        if (restored) {
            r->setProperty("backup_cleared",cleared && !backup.has(exe));
            if (!cleared) r->setProperty("warning","Windows routing was restored, but its saved backup could not be cleared.");
            else if (backup.has(exe)) r->setProperty("warning","Saved originals of processes that were not restored are still in the backup.");
        }
        if (!cleared) {
            const auto scope = selected ? " --pid " + juce::String(static_cast<juce::int64>(selected)) : juce::String{};
            r->setProperty("restore_action","ezSound.exe --mixer app-route-restore "+exe+scope+" --confirm-route-change");
        }
        return emit(result);
    }
    r->setProperty("error","Unknown app-route command or wrong argument count.");
    return emit(result);
}

}}

