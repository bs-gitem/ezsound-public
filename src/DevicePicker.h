#pragma once
#include "EZRouteCheck.h"
#include "DevicePickerCore.h"

// EZS-007 device picker: the Windows part.
// Outputs come from ez::route::snapshot() and are saved ONLY through ez::route::setOutput (one path, proven on
// hardware 2026-12-04 11:09 PM). The mic id is saved with ez::route::writeStored under the EZ Sound branch.
// Nothing here calls IPolicyConfig or changes a Windows default device.
namespace ez { namespace devices {

inline std::vector<Device> captureEndpoints(){
    using Microsoft::WRL::ComPtr;
    std::vector<Device> list;
    const HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    struct Cleanup{HRESULT hr;~Cleanup(){if(SUCCEEDED(hr))CoUninitialize();}} com{init};
    ComPtr<IMMDeviceEnumerator> mm; ComPtr<IMMDeviceCollection> all; UINT count=0;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&mm))))return list;
    if(FAILED(mm->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE|DEVICE_STATE_UNPLUGGED|DEVICE_STATE_DISABLED,&all))||FAILED(all->GetCount(&count)))return list;
    for(UINT i=0;i<count;++i){
        ComPtr<IMMDevice> d; ComPtr<IPropertyStore> props; LPWSTR id=nullptr; DWORD state=0; PROPVARIANT name; PropVariantInit(&name);
        if(FAILED(all->Item(i,&d))||FAILED(d->GetId(&id)))continue;
        Device e; e.id=juce::String(id); CoTaskMemFree(id);
        if(SUCCEEDED(d->GetState(&state)))e.active=state==DEVICE_STATE_ACTIVE;
        if(SUCCEEDED(d->OpenPropertyStore(STGM_READ,&props))&&SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&name))&&name.vt==VT_LPWSTR)e.name=juce::String(name.pwszVal);
        PropVariantClear(&name);
        e.engineCapture=e.name.contains(juce::String(endpoint::kEngineEndpointName));
        list.push_back(e);
    }
    return list;
}

class WindowsStore final : public Store {
public:
    std::vector<Device> outputs() override{
        std::vector<Device> list;
        for(const auto& e:route::snapshot().endpoints)
            list.push_back({juce::String(e.id.c_str()),juce::String(e.name.c_str()),e.active,e.driver==endpoint::Driver::fxSound,e.supportsPlayback,e.driver});
        return list;
    }
    std::vector<Device> inputs() override{return captureEndpoints();}
    juce::String storedOutput() override{return juce::String(route::readStored(kOutputValue).c_str());}
    juce::String storedMic() override{return juce::String(route::readStored(kMicValue).c_str());}
    juce::String saveOutput(const juce::String& id) override{
        auto r=route::setOutput(id);
        return bool(r["ok"])?juce::String():r["error"].toString();
    }
    juce::String saveMic(const juce::String& id) override{
        return route::writeStored(kMicValue,id.toWideCharPointer())?juce::String():juce::String("Could not store the mic choice.");
    }
};

}}
