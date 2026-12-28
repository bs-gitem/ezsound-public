#include "EZEdition.h"
#include "BJMixer.h"
#include "EZBuildInfo.h"
#include "mix/PatchSend.h"
#include "EZLiveMix.h"
#include "ezEndpointPolicy.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <thread>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"uuid.lib")

namespace bj {
using namespace juce;
using Microsoft::WRL::ComPtr;
namespace {
var object() { return var(new DynamicObject()); }
void put(var& o, const Identifier& key, const var& v) { o.getDynamicObject()->setProperty(key,v); }
var envelope(const char* operation) {
    auto out = object(); put(out,"version",1); put(out,"operation",operation); put(out,"ok",true); return out;
}
var failure(const char* operation, String message) {
    auto out = envelope(operation); put(out,"ok",false); put(out,"error",message); return out;
}
struct Handle {
    HANDLE h;
    ~Handle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
struct ComInit {
    HRESULT result = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~ComInit() { if (SUCCEEDED(result)) CoUninitialize(); }
};
void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}
String takeString(LPWSTR text) {
    String s(text ? text : L""); CoTaskMemFree(text); return s;
}
String deviceId(IMMDevice* dev) {
    LPWSTR id=nullptr;
    check(SUCCEEDED(dev->GetId(&id)),"endpoint ID unavailable");
    return takeString(id);
}
String deviceName(IMMDevice* dev) {
    ComPtr<IPropertyStore> props;
    if (FAILED(dev->OpenPropertyStore(STGM_READ,&props))) return {};
    PROPVARIANT v{}; String name;
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&v)) && v.vt==VT_LPWSTR) name=v.pwszVal;
    PropVariantClear(&v); return name;
}
struct SessionEdit {
    String endpoint,session,property;
    float value=0; bool applied=false;
};
var sessions(IMMDevice* dev, SessionEdit* edit) {
    ComPtr<IAudioSessionManager2> manager;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,
                             reinterpret_cast<void**>(manager.GetAddressOf())))) return {};
    ComPtr<IAudioSessionEnumerator> list;
    int count=0;
    if (FAILED(manager->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&count))) return {};
    Array<var> rows;
    for (int i=0;i<count;++i) {
        ComPtr<IAudioSessionControl> base; ComPtr<IAudioSessionControl2> ctl;
        if (FAILED(list->GetSession(i,&base)) || FAILED(base.As(&ctl))) continue;
        LPWSTR raw=nullptr;
        if (FAILED(ctl->GetSessionInstanceIdentifier(&raw))) continue;
        auto id=takeString(raw); auto row=object(); put(row,"id",id);
        DWORD pid=0;
        if (SUCCEEDED(ctl->GetProcessId(&pid))) {
            put(row,"pid",juce::int64(pid));
            Handle process{pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid) : nullptr};
            wchar_t path[2048]{}; DWORD len=2048;
            if (process.h && QueryFullProcessImageNameW(process.h,0,path,&len)) {
                put(row,"app",File(String(path)).getFileName());
                put(row,"path",String(path));
            }
            else if (!pid) put(row,"app","System sounds");
        }
        AudioSessionState state;
        if (SUCCEEDED(ctl->GetState(&state))) put(row,"active",state==AudioSessionStateActive);
        ComPtr<ISimpleAudioVolume> volume;
        if (SUCCEEDED(base.As(&volume))) {
            if (edit && edit->session==id) {
                auto hr=edit->property=="gain" ? volume->SetMasterVolume(edit->value,nullptr)
                                               : volume->SetMute(edit->value!=0,nullptr);
                check(SUCCEEDED(hr),"Windows session edit failed"); edit->applied=true;
            }
            float gain=0; BOOL muted=FALSE;
            if (SUCCEEDED(volume->GetMasterVolume(&gain))) put(row,"gain",gain);
            if (SUCCEEDED(volume->GetMute(&muted))) put(row,"muted",bool(muted));
        }
        ComPtr<IAudioMeterInformation> meter; float peak=0;
        if (SUCCEEDED(base.As(&meter)) && SUCCEEDED(meter->GetPeakValue(&peak))) put(row,"peak",peak);
        rows.add(row);
    }
    return rows;
}
var audio(SessionEdit* edit=nullptr, bool includeSessions=true) {
    ComInit com; check(SUCCEEDED(com.result) || com.result==RPC_E_CHANGED_MODE,"COM unavailable");
    ComPtr<IMMDeviceEnumerator> mm;
    check(SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&mm))),"Core Audio unavailable");
    auto result=object(); Array<var> rows,defaults;
    const char* roles[]{"console","multimedia","communications"};
    for (auto flow : {eRender,eCapture}) {
        const char* direction=flow==eRender?"playback":"recording";
        for (int r=0;r<3;++r) {
            ComPtr<IMMDevice> dev;
            auto row=object(); put(row,"flow",direction); put(row,"role",roles[r]);
            if (SUCCEEDED(mm->GetDefaultAudioEndpoint(flow,ERole(r),&dev))) {
                put(row,"id",deviceId(dev.Get())); put(row,"name",deviceName(dev.Get()));
            }
            defaults.add(row);
        }
        ComPtr<IMMDeviceCollection> devices; UINT count=0;
        check(SUCCEEDED(mm->EnumAudioEndpoints(flow,DEVICE_STATE_ACTIVE,&devices)) &&
              SUCCEEDED(devices->GetCount(&count)),"endpoint enumeration failed");
        for (UINT i=0;i<count;++i) {
            ComPtr<IMMDevice> dev;
            if (FAILED(devices->Item(i,&dev))) continue;
            auto id=deviceId(dev.Get()); auto row=object();
            const auto name=deviceName(dev.Get());
            put(row,"id",id); put(row,"name",name); put(row,"flow",direction);
            const auto driver=ez::endpoint::driverForWindowsEndpoint(id.toWideCharPointer());
            put(row,"relay_eligible",ez::endpoint::usable({id.toWideCharPointer(),name.toWideCharPointer(),true,false,true,driver}));
            if (includeSessions && flow==eRender) put(row,"sessions",sessions(dev.Get(),edit && edit->endpoint==id ? edit : nullptr));
            rows.add(row);
        }
    }
    put(result,"endpoints",rows); put(result,"defaults",defaults); put(result,"default_scope","calling_process"); return result;
}
}
var discoverMixer() {
    try {
        auto out=envelope("mixer.discover"); put(out,"audio",audio());
        return out;
    } catch (const std::exception& e) { return failure("mixer.discover",e.what()); }
}
var setSession(const String& endpoint,const String& session,bool mute,var value) {
    const bool valid=mute ? value.isBool() : (value.isDouble() || value.isInt()) && double(value)>=0 && double(value)<=1;
    if (!valid) return failure("session.set","Expected gain in [0,1] or a boolean mute");
    try {
        SessionEdit edit{endpoint,session,mute?"mute":"gain",mute?float(bool(value)):float(value)};
        auto state=audio(&edit); check(edit.applied,"Session unavailable");
        auto result=envelope("session.set"); put(result,"audio",state); return result;
    } catch (const std::exception& e) { return failure("session.set",e.what()); }
}
// An offline graph uses the same send gain and summing operation as controller replay.
// Inputs contain interleaved normalized floats. Each output retains the input channel order.
var renderFixture(const String& json) {
    try {
        const var spec=JSON::parse(json);
        check(spec.isObject() && spec["channels"].isInt() && spec["sources"].isArray(),"Expected channels and sources");
        const int channels=int(spec["channels"]);
        check(channels>0 && channels<=8 && spec["sources"].size()>0 && spec["sources"].size()<=32,"Invalid shape");
        constexpr std::array<const char*,6> buses{"personal","audience","voice_chat","vod1","vod2","vod3"};
        std::array<std::vector<float>,6> outputs;
        StringArray ids;
        for (auto& source:*spec["sources"].getArray()) {
            auto id=source["id"].toString(); auto samples=source["samples"]; auto routes=source["routes"];
            check(source["id"].isString() && id.isNotEmpty() && !ids.contains(id),"Expected unique source ID");
            ids.add(id);
            check(samples.isArray() && samples.size()>0 && samples.size()<=4096 && samples.size()%channels==0,"Invalid frame shape");
            check(routes.isObject(),"Expected output route map");
            std::vector<float> input;
            for (auto& sample:*samples.getArray()) {
                check((sample.isDouble() || sample.isInt()) && double(sample)>=-1 && double(sample)<=1,"Invalid sample");
                input.push_back(float(sample));
            }
            if (ids.size()==1) for (auto& dst:outputs) dst.resize(input.size(),0.f);
            check(outputs[0].size()==input.size(),"Source block lengths differ");
            for (auto& item:routes.getDynamicObject()->getProperties()) {
                auto key=item.name.toString(); size_t bus=0;
                while (bus<buses.size() && key!=buses[bus]) ++bus;
                check(bus<buses.size(),"Unknown output bus");
                const auto& route=item.value;
                auto gain=route["gain_percent"]; auto muted=route["muted"]; auto routed=route["routed"];
                check(gain.isInt() && int(gain)>=0 && int(gain)<=100 && muted.isBool() && routed.isBool(),"Invalid send");
                ez::mix::mixPatchSend(int(gain),bool(muted),bool(routed),input.data(),outputs[bus].data(),input.size());
            }
        }
        auto out=envelope("routing.render_fixture"); put(out,"mode","offline_pcm"); auto block=object();
        for (size_t i=0;i<buses.size();++i) {
            Array<var> values;
            for (auto sample:outputs[i]) values.add(sample);
            put(block,buses[i],values);
        }
        put(out,"channels",channels); put(out,"frames",int(outputs[0].size())/channels); put(out,"outputs",block);
        return out;
    } catch (const std::exception& e) { return failure("routing.render_fixture",e.what()); }
}


int mixerCommand(const StringArray& args) {
    const auto op=args[0]; var result;
    if (op=="discover" && args.size()==1) result=discoverMixer();
    else if((op=="live" || op=="validate-routing") && args.size()==3) {
        auto duration=args[1].getIntValue(); std::atomic<bool> stop{false};
        if(duration<1||duration>120000||String(duration)!=args[1]) result=failure("routing.live","Duration must be 1 to 120000 milliseconds");
        else result=runLiveMix(JSON::parse(args[2]),stop,unsigned(duration),{},{},{},op=="validate-routing");
    }
    else if (op=="render" && args.size()==1) {
        const auto handle=GetStdHandle(STD_INPUT_HANDLE);
        const auto type=GetFileType(handle);
        MemoryOutputStream input;
        DWORD n=0; char buf[4096]; bool valid=type==FILE_TYPE_PIPE || type==FILE_TYPE_DISK;
        while (valid) {
            if (!ReadFile(handle,buf,sizeof(buf),&n,nullptr)) { valid=GetLastError()==ERROR_BROKEN_PIPE; break; }
            if (!n) break;
            valid=input.getDataSize()+n <= 4*1024*1024 && input.write(buf,n);
        }
        result=valid ? renderFixture(input.toUTF8()) : failure("routing.render_fixture","Expected up to 4 MiB of JSON on stdin");
    }
    else if (op=="render" && args.size()==2) result=renderFixture(args[1]);
    else result=failure("mixer","Unknown command. To use EZ Sound, run ezSound.exe with nothing after it. The mixer opens.");
    put(result,"build_id",EZ_SOUND_BUILD_ID);
    auto message=JSON::toString(result,true)+"\n"; auto bytes=message.toRawUTF8();
    const DWORD size=DWORD(message.getNumBytesAsUTF8()); DWORD written=0;
    // The watchdog starts its child without stdout. That must not hide the result; 3 means a real stream failed.
    const auto output=GetStdHandle(STD_OUTPUT_HANDLE);
    const bool hasOutput=GetFileType(output)!=FILE_TYPE_UNKNOWN;
    const bool delivered=hasOutput && WriteFile(output,bytes,size,&written,nullptr) && size==written;
    const bool ok=bool(result["ok"]);
    if (hasOutput && !delivered) return 3;
    return ok ? 0 : 2;
}

}
