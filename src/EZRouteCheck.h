#pragma once
#include <JuceHeader.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include "ezEndpointPolicy.h"
#include "ezRegistryNamespace.h"
#include "ezRouteTrace.h"
#include "DevicePickerCore.h"
#include "AppRouter.h"

// Command-line checks for the EZ Sound output route.
//   --mixer policy-check        Pure logic test. No device, no registry. Safe at any time.
//   --mixer route-check         Read-only report: endpoints, stored choice, the output the engine will open.
//   --mixer set-output <name>   Stores the output choice in EZ Sound's own registry branch. Changes no Windows setting.
namespace ez { namespace route {

using Microsoft::WRL::ComPtr;

struct Endpoint { std::wstring id, name; bool active=false, supportsPlayback=false; endpoint::Driver driver=endpoint::Driver::unresolved; };
struct Snapshot { std::vector<Endpoint> endpoints; std::wstring defaultSeenByThisApp; bool ok=false; };

// The engine stores device ids below SOFTWARE\DFX\<version>\<vendor>\devices (sndDevicesReg.cpp).
// The same mapping that the engine uses gives the EZ Sound location.
inline std::wstring storedKey(const wchar_t* value) {
    return registry::privatePath(registry::kCurrentUserClass,(std::wstring(L"SOFTWARE\\DFX\\13\\23\\devices\\")+value).c_str());
}
inline std::wstring readStored(const wchar_t* value) {
    wchar_t text[512]{}; DWORD bytes=sizeof(text)-sizeof(wchar_t);
    const LSTATUS status=RegGetValueW(HKEY_CURRENT_USER,storedKey(value).c_str(),nullptr,RRF_RT_REG_SZ,nullptr,text,&bytes);
    trace::line(L"gui reg read HKCU\\%ls status=%ld value=%ls",storedKey(value).c_str(),long(status),status==ERROR_SUCCESS?text:L"");
    if (status!=ERROR_SUCCESS) return {};
    return text;
}
inline bool writeStored(const wchar_t* value,const std::wstring& data) {
    HKEY key=nullptr;
    trace::line(L"gui reg write HKCU\\%ls value=%ls",storedKey(value).c_str(),data.c_str());
    if (RegCreateKeyExW(HKEY_CURRENT_USER,storedKey(value).c_str(),0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS) return false;
    const bool ok=RegSetValueExW(key,nullptr,0,REG_SZ,reinterpret_cast<const BYTE*>(data.c_str()),DWORD((data.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
    RegCloseKey(key); return ok;
}

inline endpoint::Candidate candidateFor(const Endpoint& e) {
    return {e.id.c_str(),e.name.c_str(),e.active,e.driver==endpoint::Driver::fxSound,e.supportsPlayback,e.driver};
}

inline const char* driverName(endpoint::Driver driver) {
    switch (driver) {
    case endpoint::Driver::fxSound: return "fxsound";
    case endpoint::Driver::beacn: return "beacn";
    case endpoint::Driver::other: return "other";
    default: return "unresolved";
    }
}

inline bool knownLoop(endpoint::Driver driver) {
    return driver==endpoint::Driver::fxSound || driver==endpoint::Driver::beacn;
}

// Core Audio facts about one playback endpoint. The caller has COM initialized.
inline Endpoint describe(IMMDevice& d,const std::wstring& id) {
    Endpoint e; e.id=id;
    ComPtr<IPropertyStore> props; DWORD state=0; PROPVARIANT name; PropVariantInit(&name);
    if (SUCCEEDED(d.GetState(&state))) e.active=state==DEVICE_STATE_ACTIVE;
    if (SUCCEEDED(d.OpenPropertyStore(STGM_READ,&props)) && SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&name)) && name.vt==VT_LPWSTR) e.name=name.pwszVal;
    PropVariantClear(&name);
    e.driver=endpoint::driverForWindowsEndpoint(e.id.c_str());
    if (e.active && e.driver==endpoint::Driver::other) {
        ComPtr<IAudioClient> client;
        WAVEFORMATEX* format=nullptr;
        if (SUCCEEDED(d.Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(client.GetAddressOf()))) &&
            SUCCEEDED(client->GetMixFormat(&format)) && format!=nullptr)
            e.supportsPlayback=format->nChannels>=2;
        CoTaskMemFree(format);
    }
    return e;
}

// One endpoint by id. An unknown id gives an inactive endpoint.
inline Endpoint lookup(const std::wstring& id) {
    const HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    struct Cleanup{HRESULT hr;~Cleanup(){if(SUCCEEDED(hr))CoUninitialize();}} com{init};
    ComPtr<IMMDeviceEnumerator> mm; ComPtr<IMMDevice> d;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&mm))) ||
        FAILED(mm->GetDevice(id.c_str(),&d))) return {id};
    return describe(*d.Get(),id);
}

inline Snapshot snapshot() {
    Snapshot s;
    const HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    struct Cleanup{HRESULT hr;~Cleanup(){if(SUCCEEDED(hr))CoUninitialize();}} com{init};
    ComPtr<IMMDeviceEnumerator> mm; ComPtr<IMMDeviceCollection> all; UINT count=0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&mm)))) return s;
    if (FAILED(mm->EnumAudioEndpoints(eRender,DEVICE_STATEMASK_ALL,&all)) || FAILED(all->GetCount(&count))) return s;
    for (UINT i=0;i<count;++i) {
        ComPtr<IMMDevice> d; LPWSTR id=nullptr;
        if (FAILED(all->Item(i,&d)) || FAILED(d->GetId(&id))) continue;
        const std::wstring text=id; CoTaskMemFree(id);
        s.endpoints.push_back(describe(*d.Get(),text));
    }
    ComPtr<IMMDevice> def; LPWSTR id=nullptr;
    if (SUCCEEDED(mm->GetDefaultAudioEndpoint(eRender,eConsole,&def)) && SUCCEEDED(def->GetId(&id))) { s.defaultSeenByThisApp=id; CoTaskMemFree(id); }
    s.ok=true; return s;
}

inline std::vector<endpoint::Candidate> candidates(const Snapshot& s) {
    std::vector<endpoint::Candidate> list;
    for (auto& e:s.endpoints) list.push_back(candidateFor(e));
    return list;
}
inline const Endpoint* find(const Snapshot& s,const std::wstring& id) {
    for (auto& e:s.endpoints) if (e.id==id) return &e;
    return nullptr;
}
inline int emit(const juce::var& result) {
    auto message=juce::JSON::toString(result,false)+"\n"; DWORD written=0;
    if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),message.toRawUTF8(),DWORD(message.getNumBytesAsUTF8()),&written,nullptr)) return 3;
    return bool(result["ok"])?0:2;
}

inline juce::var report() {
    auto result=juce::var(new juce::DynamicObject()); auto* r=result.getDynamicObject();
    r->setProperty("operation","route.check");
    const auto s=snapshot();
    if (!s.ok) { r->setProperty("ok",false); r->setProperty("error","Core Audio unavailable"); return result; }
    const auto user=readStored(L"user_selected_playback"), recent=readStored(L"most_recent_playback");
    const auto list=candidates(s);
    const auto choice=endpoint::choose(list.data(),int(list.size()),user.c_str(),recent.c_str(),s.defaultSeenByThisApp.c_str());
    juce::Array<juce::var> rows;
    for (auto& e:s.endpoints) {
        auto row=juce::var(new juce::DynamicObject()); auto* o=row.getDynamicObject();
        o->setProperty("name",juce::String(e.name.c_str())); o->setProperty("id",juce::String(e.id.c_str()));
        o->setProperty("active",e.active); o->setProperty("loop",knownLoop(e.driver));
        o->setProperty("driver",driverName(e.driver));
        o->setProperty("supports_playback",e.supportsPlayback);
        rows.add(row);
    }
    r->setProperty("endpoints",rows);
    r->setProperty("registry",juce::String(storedKey(L"").c_str()));
    r->setProperty("stored_user_selected",juce::String(user.c_str()));
    r->setProperty("stored_most_recent",juce::String(recent.c_str()));
    const auto* seen=find(s,s.defaultSeenByThisApp);
    r->setProperty("default_seen_by_this_app",seen?juce::String(seen->name.c_str()):juce::String());
    // True when a mixer owns the default, or a per-app output rule sends this app to a mixer channel.
    r->setProperty("default_is_loop",seen!=nullptr && knownLoop(seen->driver));
    r->setProperty("output",choice.index>=0?juce::String(s.endpoints[size_t(choice.index)].name.c_str()):juce::String());
    r->setProperty("output_id",choice.index>=0?juce::String(s.endpoints[size_t(choice.index)].id.c_str()):juce::String());
    r->setProperty("reason",juce::String(endpoint::reasonText(choice.reason)));
    if (choice.index<0) {
        const endpoint::Candidate* saved=nullptr;
        for (const auto& candidate:list)
            if (user==candidate.id) { saved=&candidate; break; }
        r->setProperty("error",juce::String(endpoint::refusalText(user.c_str(),saved)));
    }
    r->setProperty("changes_windows_default",false);
    r->setProperty("ok",choice.index>=0);
    return result;
}

// Stores the output choice. `wanted` is an endpoint id, or text that one usable endpoint name contains.
inline juce::var setOutput(const juce::String& wanted) {
    auto result=juce::var(new juce::DynamicObject()); auto* r=result.getDynamicObject();
    r->setProperty("operation","route.set-output"); r->setProperty("ok",false);
    const auto s=snapshot();
    if (!s.ok) { r->setProperty("error","Core Audio unavailable"); return result; }
    if (wanted.trim().isEmpty()) { r->setProperty("error","Specify a playback endpoint ID or name."); return result; }
    const Endpoint* match=find(s,wanted.toWideCharPointer());
    if (match==nullptr) {
        for (const auto& e:s.endpoints) {
            if (!e.active || !juce::String(e.name.c_str()).containsIgnoreCase(wanted)) continue;
            if (match!=nullptr) { r->setProperty("error","More than one active output matches. Use the endpoint ID."); return result; }
            match=&e;
        }
    }
    if (match==nullptr) { r->setProperty("error","No active output matches."); return result; }
    const auto candidate=candidateFor(*match);
    if (const auto* reason=endpoint::refusalText(candidate.id,&candidate)) { r->setProperty("error",juce::String(reason)); return result; }
    if (!writeStored(L"user_selected_playback",match->id)) { r->setProperty("error","Could not store the choice"); return result; }
    r->setProperty("output",juce::String(match->name.c_str())); r->setProperty("output_id",juce::String(match->id.c_str()));
    r->setProperty("ok",true); return result;
}

// Pure logic test of ezEndpointPolicy.h and ezRegistryNamespace.h.
inline int policyCheck() {
    bool ok=true;
    auto expect=[&](bool c,const char* what){ if(!c){ ok=false; std::fprintf(stderr,"policy-check FAIL: %s\n",what); } };
    using namespace endpoint;

    expect(formsLoop(L"Game (BEACN Mix Create)",false),"a BEACN channel is a loop endpoint");
    expect(formsLoop(L"System (BEACN Mix Create)",false),"the BEACN System channel is a loop endpoint");
    expect(formsLoop(L"FxSound Speakers (FxSound Audio Enhancer)",true),"the engine capture endpoint is a loop endpoint");
    expect(!formsLoop(L"Living Room TV (NVIDIA High Definition Audio)",false),"the TV is not a loop endpoint");
    expect(!formsLoop(nullptr,false),"a missing name is not a loop endpoint");

    // The PC state of 2026-12-04: the TV endpoint was created again with a new id.
    const Candidate pc[]={
        {L"tv-old",L"Living Room TV (NVIDIA High Definition Audio)",false,false},
        {L"game",       L"Game (BEACN Mix Create)",true,false},
        {L"system",     L"System (BEACN Mix Create)",true,false},
        {L"fx",         L"FxSound Speakers (FxSound Audio Enhancer)",true,true},
        {L"tv",    L"Living Room TV (NVIDIA High Definition Audio)",true,false},
        {L"k32",        L"Sceptre K32 (NVIDIA High Definition Audio)",true,false},
        {L"mono",       L"Mono output",true,false,false}};
    const int n=int(std::size(pc));
    auto id=[&](Choice c){ return c.index<0?std::wstring():std::wstring(pc[c.index].id); };

    // Positive control: the FxSound rule "play on the Windows default unless it is the engine device".
    // With the BEACN per-app rule the default is "Game". The old rule must select the loop endpoint,
    // or this scenario does not show the fault.
    auto legacy=[&](const wchar_t* def){ for(int i=0;i<n;++i) if(!pc[i].isEngineCaptureEndpoint && wcscmp(pc[i].id,def)==0) return i; return -1; };
    const int old=legacy(L"game");
    expect(old>=0 && formsLoop(pc[old].friendlyName,false),"control: the old rule selects the BEACN channel");

    auto c=choose(pc,n,L"tv",L"k32",L"game");
    expect(id(c)==L"tv" && c.reason==Reason::userSelected,"the exact saved ID wins with a duplicate friendly name");
    expect(choose(pc,n,L"game",L"tv",L"k32").index<0,"a saved BEACN endpoint is refused");
    expect(choose(pc,n,L"fx",L"k32",L"tv").index<0,"a saved engine endpoint is refused");
    expect(choose(pc,n,L"tv-old",L"tv",L"k32").index<0,"an inactive saved ID is refused");
    expect(choose(pc,n,L"mono",L"tv",L"k32").index<0,"an unsupported saved format is refused");
    c=choose(pc,n,L"obsolete",L"tv",L"k32");
    expect(c.index<0 && c.reason==Reason::none,"a missing saved ID does not select an alternative");
    expect(choose(pc,n,L"",L"tv",L"k32").index<0,"empty saved ID requires explicit selection");
    expect(choose(pc,n,nullptr,L"tv",L"k32").index<0,"null saved ID requires explicit selection");
    expect(choose(pc,0,L"tv",L"tv",L"tv").index<0,"an empty endpoint list is safe");
    expect(refusalText(L"mono",&pc[n-1])!=nullptr,"unsupported format has a refusal message");

    using registry::privatePath;
    const std::wstring registryRoot = registry::currentUserRoot();
    expect(privatePath(4,L"SOFTWARE\\DFX\\13\\23\\devices\\most_recent_playback")==registryRoot+L"\\13\\23\\devices\\most_recent_playback","per-user engine state moves to the selected EZ Sound branch");
    expect(privatePath(4,L"software\\dfx\\13")==registryRoot+L"\\13","the mapping ignores letter case");
    expect(privatePath(4,L"SOFTWARE\\DFX")==registryRoot,"the root key moves");
    expect(privatePath(2,L"SOFTWARE\\DFX\\23\\devices\\dfx_guid")==L"SOFTWARE\\DFX\\23\\devices\\dfx_guid","the driver's machine key does not move");
    expect(privatePath(4,L"SOFTWARE\\DFX Demo\\1")==L"SOFTWARE\\DFX Demo\\1","a different product key does not move");
    expect(privatePath(4,L"AppEvents\\Schemes")==L"AppEvents\\Schemes","other per-user keys do not move");
    expect(privatePath(4,nullptr).empty(),"a null path is safe");
    registry::Remapped remapped; wchar_t path[]=L"SOFTWARE\\DFX\\13";
    expect(remapped.apply(4,nullptr)==nullptr,"a null path stays null for the caller's null check");
    expect(std::wstring(remapped.apply(4,path))==registryRoot+L"\\13","the reg module wrapper maps the path");
    expect(storedKey(L"user_selected_playback")==registryRoot+L"\\13\\23\\devices\\user_selected_playback","the route tools use the engine location");
    // EZS-007 device picker: fake endpoint list. A loop endpoint chosen through the picker is refused.
    devices::coreCheck(expect);
    expect(storedKey(devices::kOutputValue)==storedKey(L"user_selected_playback"),"the picker output uses the engine's stored value");
    expect(storedKey(devices::kMicValue)==registryRoot+L"\\13\\23\\devices\\user_selected_capture","the picker mic choice is stored in the selected EZ Sound branch");
    // EZS-004 per-app routing: rules, refusals (ezSound.exe -> Game), save/load/conflict. Temp files only.
    apps::routerCheck(expect);
    return ok?0:2;
}

}}
