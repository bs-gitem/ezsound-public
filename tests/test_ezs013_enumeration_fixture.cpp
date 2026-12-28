#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <memory>
#include <cstdio>
#include <string>

#include "ezDeviceEnumeration.h"

const PROPERTYKEY fixtureFormFactor{{0xEF5013, 0, 0, {0}}, 1};
#define PKEY_AudioEndpoint_FormFactor fixtureFormFactor

constexpr int SND_DEVICES_MAX_NUM_DEVICES = 64;
constexpr int PT_MAX_GENERIC_STRLEN = 512;
constexpr int OKAY = 0, NOT_OKAY = 1;
constexpr int SND_DEVICES_DEVICE_NOT_PRESENT = -1;
constexpr int SND_DEVICES_INSTANCE_CREATE_FAILED = -16, SND_DEVICES_ENUMERATE_FAILED = -17;
constexpr int SND_DEVICES_GETCOUNT_FAILED = -19, SND_DEVICES_GETID_FAILED = -20;
constexpr int SND_DEVICES_GET_AUDIOENDPOINT_FAILED = -22, SND_DEVICES_GET_INDEXED_DEVICE_FAILED = -23;
constexpr int SND_DEVICES_DEVICE_OPERATION_COMPLETED = 0;
constexpr auto SND_DEVICES_DFX_DEVICE_STRING = L"FxSound Audio Enhancer";
#define PT_DECLSPEC
#define SND_DEVICES_SET_STATUS_AND_RETURN_OK(status) { cast_handle->function_status = status; return OKAY; }

int allocations = 0;
void WINAPI freeId(void* value)
{
    if (value != nullptr)
        --allocations;
    CoTaskMemFree(value);
}

struct Store
{
    bool failDescription = false;
    bool nonString = false;
    std::wstring label = L"Identical name";

    HRESULT GetValue(REFPROPERTYKEY key, PROPVARIANT* value)
    {
        if (IsEqualPropertyKey(key, PKEY_AudioEndpoint_FormFactor))
            return E_FAIL;
        const bool description = IsEqualPropertyKey(key, PKEY_Device_DeviceDesc);
        if (description && failDescription)
            return E_ACCESSDENIED;
        if (nonString)
        {
            value->vt = VT_UI4;
            value->uintVal = 12;
            return S_OK;
        }
        const auto& text = description ? std::wstring(L"Speakers") : label;
        value->vt = VT_LPWSTR;
        value->pwszVal = static_cast<wchar_t*>(CoTaskMemAlloc((text.size() + 1) * sizeof(wchar_t)));
        wmemcpy(value->pwszVal, text.c_str(), text.size() + 1);
        return S_OK;
    }
};

struct Device
{
    Store store;
    std::wstring id = L"physical";
    DWORD state = DEVICE_STATE_ACTIVE;
    bool idFails = false;

    void Release() {}
    HRESULT GetId(wchar_t** value)
    {
        if (idFails)
            return E_ACCESSDENIED;
        *value = static_cast<wchar_t*>(CoTaskMemAlloc((id.size() + 1) * sizeof(wchar_t)));
        wmemcpy(*value, id.c_str(), id.size() + 1);
        ++allocations;
        return S_OK;
    }
    HRESULT OpenPropertyStore(DWORD, Store** props) { *props = &store; return S_OK; }
    HRESULT GetState(DWORD* value) { *value = state; return S_OK; }
    HRESULT Activate(int, int, void*, void**) { return E_NOINTERFACE; }
};

struct Collection
{
    Device slots[64];
    unsigned count = 0;
    int accesses = 0;
    bool invalidIndex = false;
    HRESULT GetCount(unsigned* value) { *value = count; return S_OK; }
    HRESULT Item(unsigned index, Device** item)
    {
        ++accesses;
        if (index >= 64)
        {
            invalidIndex = true;
            return E_INVALIDARG;
        }
        *item = &slots[index];
        return S_OK;
    }
};

struct Enumerator
{
    Collection devices;
    Device defaultDevice;
    HRESULT EnumAudioEndpoints(EDataFlow, DWORD, Collection** value) { *value = &devices; return S_OK; }
    HRESULT GetDefaultAudioEndpoint(EDataFlow, ERole, Device** value) { *value = &defaultDevice; return S_OK; }
} fixture;

using IMMDevicePtr = Device*;
using IPropertyStorePtr = Store*;
using IMMDeviceCollectionPtr = Collection*;
using IMMDeviceEnumeratorPtr = Enumerator*;
using PT_HANDLE = void;
HRESULT createFake(int, void*, DWORD, int, void** value) { *value = &fixture; return S_OK; }

struct sndDevicesHdlType
{
    int CLSID_MMDeviceEnumerator = 0, IID_IMMDeviceEnumerator = 0, IID_IAudioClient = 0;
    int numRealDevices = 0, numPreviousRealDevices = 0, totalNumDevices = 0;
    int defaultDeviceNum = -1, dfxDeviceNum = -1, function_status = 0;
    Device* pAllDevices[64]{};
    Device *pCaptureDevice = nullptr, *pPlaybackDevice = nullptr;
    wchar_t pwszID[64][512]{}, pwszIDPreviousRealDevices[64][512]{};
    wchar_t deviceFriendlyName[64][512]{}, deviceDescription[64][512]{}, deviceFormFactor[64][512]{};
    wchar_t* pwszIDRealDevices[64]{};
    wchar_t* deviceFriendlyNameRealDevices[64]{};
    wchar_t* deviceDescriptionRealDevices[64]{};
    DWORD deviceState[64]{};
    int deviceNumChannel[64]{};
    bool deviceIsSafeRender[64]{};
};

int sndDevicesGetFormatFromID(PT_HANDLE*, wchar_t*, WAVEFORMATEX* format, int* status)
{
    format->nChannels = 2;
    *status = 0;
    return OKAY;
}

int pstrCalcLocationOfStrInStr_Wide(const wchar_t* name, const wchar_t* needle, int, int*, int* found)
{
    *found = wcsstr(name, needle) != nullptr;
    return OKAY;
}

namespace fixtureidentity {
ez::endpoint::Driver endpointDriver(const wchar_t* endpointId)
{
    return wcscmp(endpointId, L"capture") == 0 ? ez::endpoint::Driver::fxSound : ez::endpoint::Driver::other;
}
}

#define CoTaskMemFree freeId
#define CoCreateInstance createFake
// INSERT_ENUMERATION_SUPPORT
// INSERT_ENUMERATION
#undef CoTaskMemFree
#undef CoCreateInstance

bool test12_capacity()
{
    auto handle = std::make_unique<sndDevicesHdlType>();
    fixture = {};
    fixture.devices.count = 64;
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    if (fixture.devices.accesses != 64 || handle->totalNumDevices != 64)
        return false;
    fixture.devices.accesses = 0;
    fixture.devices.count = 65;
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    return !fixture.devices.invalidIndex && handle->totalNumDevices <= 64 && allocations == 0;
}

#ifndef EZS013_BASELINE
bool test05_same_capture_id_cannot_render()
{
    auto handle = std::make_unique<sndDevicesHdlType>();
    fixture = {};
    fixture.devices.count = 2;
    fixture.devices.slots[0].id = L"capture";
    fixture.devices.slots[1].id = L"capture";
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    return handle->dfxDeviceNum >= 0 && handle->numRealDevices == 0 && allocations == 0;
}

bool test13_unsafe_properties_are_rejected()
{
    auto handle = std::make_unique<sndDevicesHdlType>();
    fixture = {};
    fixture.devices.count = 2;
    fixture.devices.slots[0].store.nonString = true;
    fixture.devices.slots[1].store.label.assign(PT_MAX_GENERIC_STRLEN + 10, L'x');
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    return handle->numRealDevices == 0 && handle->pwszID[0][0] == L'\0'
        && handle->pwszID[1][0] == L'\0' && allocations == 0;
}

bool test14_failed_queries_remain_unpublished_and_free_ids()
{
    auto handle = std::make_unique<sndDevicesHdlType>();
    fixture = {};
    fixture.devices.count = 2;
    fixture.defaultDevice.idFails = true;
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    if (allocations != 0 || handle->function_status != SND_DEVICES_GETID_FAILED || fixture.devices.accesses != 0)
        return false;
    fixture.defaultDevice.idFails = false;
    fixture.devices.slots[1].idFails = true;
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    if (allocations != 0 || handle->function_status != SND_DEVICES_GETID_FAILED || handle->totalNumDevices != 0)
        return false;
    fixture.devices.slots[1].idFails = false;
    fixture.devices.slots[0].id = L"new";
    fixture.devices.slots[0].store.failDescription = true;
    sndDevices_GetAll(handle.get(), &handle->totalNumDevices);
    return handle->pwszID[0][0] == L'\0' && handle->numRealDevices == 1 && allocations == 0;
}
#endif

int main()
{
    const bool capacity = test12_capacity();
    std::printf("12 %s\n", capacity ? "PASS" : "FAIL");
#ifdef EZS013_BASELINE
    return capacity ? 0 : 1;
#else
    const bool same = test05_same_capture_id_cannot_render();
    const bool properties = test13_unsafe_properties_are_rejected();
    const bool transaction = test14_failed_queries_remain_unpublished_and_free_ids();
    std::printf("05 %s\n13 %s\n14 %s\n", same ? "PASS" : "FAIL", properties ? "PASS" : "FAIL",
        transaction ? "PASS" : "FAIL");
    return capacity && same && properties && transaction ? 0 : 1;
#endif
}
