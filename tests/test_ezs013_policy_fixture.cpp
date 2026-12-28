#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <memory>
#include <cstdio>

using PT_HANDLE = void;
#define PT_DECLSPEC
#define SND_DEVICES_SET_STATUS_AND_RETURN_OK(status) { cast_handle->function_status = status; return OKAY; }
constexpr int OKAY = 0, NOT_OKAY = 1;
constexpr int SND_DEVICES_DEVICE_OPERATION_COMPLETED = 0, SND_DEVICES_DEVICE_NOT_PRESENT = -1;
constexpr int SND_DEVICES_DEVICE_SET_FORMAT_FAILED = -36, SND_DEVICES_DEVICE_GET_FORMAT_FAILED = -35;
constexpr int SND_DEVICES_INSTANCE_CREATE_FAILED = -16, SND_DEVICES_NULL_CAPTURE_DEVICE = -37;
constexpr int SND_DEVICES_NULL_PLAYBACK_DEVICE = -38;
constexpr int SND_DEVICES_TARGETED_REAL_PLAYBACK = 1, SND_DEVICES_CAPTURE = 2;
constexpr int SND_DEVICES_VIRTUAL_PLAYBACK_DFX = 3, SND_DEVICES_DEFAULT = 4;
constexpr int SND_DEVICES_DFX_SAMP_FREQ_44_1 = 0, SND_DEVICES_DFX_SAMP_FREQ_48 = 1;
constexpr int SND_DEVICES_MIN_NUM_CHANS = 2, SND_DEVICES_MAX_NUM_CHANS = 8;

int references = 0, allocations = 0, defaultWrites[6]{};
HRESULT queryStatus = S_OK;
bool allocateOnFailure = false;
WAVEFORMATEXTENSIBLE current{};
struct __declspec(uuid("00000001-0000-4000-8000-000000000010")) CPolicyConfigVistaClient {};

struct __declspec(uuid("00000001-0000-4000-8000-000000000011")) IPolicyConfigVista : IUnknown
{
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override { return --references; }
    HRESULT GetDeviceFormat(const wchar_t*, BOOL, WAVEFORMATEXTENSIBLE** value)
    {
        if (SUCCEEDED(queryStatus) || allocateOnFailure)
        {
            *value = static_cast<WAVEFORMATEXTENSIBLE*>(CoTaskMemAlloc(sizeof(current)));
            **value = current;
            ++allocations;
        }
        return queryStatus;
    }
    HRESULT SetDeviceFormat(const wchar_t*, WAVEFORMATEXTENSIBLE* value, void*)
    {
        current = *value;
        return S_OK;
    }
    HRESULT SetDefaultEndpoint(const wchar_t*, unsigned role) { ++defaultWrites[role]; return S_OK; }
} fake;

HRESULT fakeCreate(REFCLSID, void*, DWORD, REFIID, void** value)
{
    fake.AddRef();
    *value = &fake;
    return S_OK;
}

void WINAPI freeFormat(void* value)
{
    if (value)
        --allocations;
    CoTaskMemFree(value);
}

struct sndDevicesHdlType
{
    int dfxDeviceNum = 0, playbackDeviceNum = -1, captureDeviceNum = -1, function_status = 0;
    wchar_t pwszID[1][512]{L"fixture"};
    void* pAllDevices[1]{this};
    void *pPlaybackDevice = nullptr, *pCaptureDevice = nullptr;
    wchar_t savedCaptureFormatId[512]{};
    WAVEFORMATEXTENSIBLE savedCaptureFormat{};
    bool captureFormatIsSaved = false;
};

int sndDevices_UtilsGetIndexFromID(PT_HANDLE*, wchar_t*, int* index) { *index = 0; return OKAY; }

#define CoCreateInstance fakeCreate
#define CoTaskMemFree freeFormat
// INSERT_POLICY
#undef CoTaskMemFree
#undef CoCreateInstance

bool test01_default_roles_are_never_written()
{
    sndDevicesHdlType handle;
    int status = 0;
    // Startup, selection, restart and exit all use the same default role setter.
    const int types[] = {SND_DEVICES_DEFAULT, SND_DEVICES_TARGETED_REAL_PLAYBACK,
                         SND_DEVICES_CAPTURE, SND_DEVICES_DEFAULT};
    for (const auto type : types)
        if (sndDevicesSetDeviceType(&handle, type, handle.pwszID[0], &status) != OKAY)
            return false;
    for (const auto writes : defaultWrites)
        if (writes != 0)
            return false;
    return handle.playbackDeviceNum == 0 && handle.captureDeviceNum == 0;
}

bool test09_failed_format_queries_release_policy()
{
    sndDevicesHdlType handle;
    int status = 0;
    queryStatus = E_ACCESSDENIED;
    for (bool providesMemory : {false, true})
    {
        allocateOnFailure = providesMemory;
        sndDevicesSetDfxDeviceSampleRateAndChannels(&handle, SND_DEVICES_DFX_SAMP_FREQ_48, 2, &status);
        if (references != 0 || allocations != 0 || status != SND_DEVICES_DEVICE_GET_FORMAT_FAILED)
            return false;
    }
    queryStatus = S_OK;
    return true;
}

bool test20_restores_exact_format()
{
    sndDevicesHdlType handle;
    int status = 0;
    current.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    current.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    current.Format.nSamplesPerSec = 44100;
    current.Format.nChannels = 6;
    current.Format.wBitsPerSample = 32;
    current.dwChannelMask = 1551;
    if (sndDevicesSetDfxDeviceSampleRateAndChannels(&handle, SND_DEVICES_DFX_SAMP_FREQ_48, 2, &status) != OKAY ||
        current.Format.nSamplesPerSec != 48000 || current.Format.nChannels != 2)
        return false;
    return SUCCEEDED(sndDevicesRestoreCaptureFormat(&handle)) && current.Format.nSamplesPerSec == 44100 &&
        current.Format.nChannels == 6 && current.dwChannelMask == 1551 && references == 0 && allocations == 0;
}

int main()
{
    const bool defaults = test01_default_roles_are_never_written();
    const bool releases = test09_failed_format_queries_release_policy();
    const bool format = test20_restores_exact_format();
    std::printf("01 %s\n09 %s\n20 %s\n", defaults ? "PASS" : "FAIL", releases ? "PASS" : "FAIL",
        format ? "PASS" : "FAIL");
    return defaults && releases && format ? 0 : 1;
}
