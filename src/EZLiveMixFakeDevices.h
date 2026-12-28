// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Test-only fake Core Audio endpoints. The offline mute wiring check hands them to runLiveMix, so the whole mix
// path runs without a sound device: capture endpoints play a steady tone, render endpoints record every block.
// Include from EZLiveMix.cpp only. Nothing here is used by the running app.
#pragma once

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace bj::fake {

constexpr UINT32 blockFrames = 480;
constexpr float captureLevel = .5f;

// What one fake render endpoint was given: one entry per block, interleaved stereo.
struct Heard {
    std::vector<std::vector<float>> blocks;
};

// IUnknown for a fake that implements one or more COM interfaces. Fakes are created with one reference.
template<class Derived, class... Interfaces>
class Com : public Interfaces... {
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --references;
        if (left == 0)
            delete static_cast<Derived*>(this);
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id == __uuidof(IUnknown))
            *out = static_cast<std::tuple_element_t<0, std::tuple<Interfaces...>>*>(this);
        else if (!(offer<Interfaces>(id, out) || ...))
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

protected:
    virtual ~Com() = default;

private:
    template<class I> bool offer(REFIID id, void** out)
    {
        if (id != __uuidof(I))
            return false;
        *out = static_cast<I*>(this);
        return true;
    }
    std::atomic<ULONG> references{1};
};

class Render final : public Com<Render, IAudioRenderClient> {
public:
    explicit Render(Heard& heard) : heard(heard), scratch(blockFrames * 2) {}
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT32 frames, BYTE** data) override
    {
        if (frames > blockFrames)
            return AUDCLNT_E_BUFFER_TOO_LARGE;
        *data = reinterpret_cast<BYTE*>(scratch.data());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32 frames, DWORD) override
    {
        heard.blocks.emplace_back(scratch.begin(), scratch.begin() + frames * 2);
        return S_OK;
    }

private:
    Heard& heard;
    std::vector<float> scratch;
};

class Capture final : public Com<Capture, IAudioCaptureClient> {
public:
    Capture() : tone(blockFrames * 2, captureLevel) {}
    HRESULT STDMETHODCALLTYPE GetNextPacketSize(UINT32* frames) override
    {
        *frames = blockFrames;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** data, UINT32* frames, DWORD* flags, UINT64*, UINT64*) override
    {
        *data = reinterpret_cast<BYTE*>(tone.data());
        *frames = blockFrames;
        *flags = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32) override { return S_OK; }

private:
    std::vector<float> tone;
};

class Client final : public Com<Client, IAudioClient> {
public:
    Client(bool capture, Heard& heard) : capture(capture), heard(heard) {}
    HRESULT STDMETHODCALLTYPE Initialize(AUDCLNT_SHAREMODE, DWORD, REFERENCE_TIME, REFERENCE_TIME,
                                         const WAVEFORMATEX*, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32* frames) override { *frames = blockFrames; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetStreamLatency(REFERENCE_TIME* latency) override { *latency = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32* padding) override { *padding = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE IsFormatSupported(AUDCLNT_SHAREMODE, const WAVEFORMATEX*, WAVEFORMATEX**) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDevicePeriod(REFERENCE_TIME*, REFERENCE_TIME*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Start() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Stop() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Reset() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetService(REFIID id, void** service) override
    {
        if (capture && id == __uuidof(IAudioCaptureClient)) {
            *service = static_cast<IAudioCaptureClient*>(new Capture);
            return S_OK;
        }
        if (!capture && id == __uuidof(IAudioRenderClient)) {
            *service = static_cast<IAudioRenderClient*>(new Render(heard));
            return S_OK;
        }
        *service = nullptr;
        return E_NOINTERFACE;
    }

private:
    bool capture;
    Heard& heard;
};

class Device final : public Com<Device, IMMDevice, IMMEndpoint> {
public:
    Device(bool capture, Heard& heard) : capture(capture), heard(heard) {}
    HRESULT STDMETHODCALLTYPE Activate(REFIID id, DWORD, PROPVARIANT*, void** out) override
    {
        if (id != __uuidof(IAudioClient)) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = static_cast<IAudioClient*>(new Client(capture, heard));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OpenPropertyStore(DWORD, IPropertyStore**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetId(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetState(DWORD* state) override { *state = DEVICE_STATE_ACTIVE; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetDataFlow(EDataFlow* flow) override { *flow = capture ? eCapture : eRender; return S_OK; }

private:
    bool capture;
    Heard& heard;
};

class Enumerator final : public Com<Enumerator, IMMDeviceEnumerator> {
public:
    // `capture` and `render` are endpoint ids. Each render endpoint records into heard[id].
    Enumerator(std::map<std::wstring, Heard>& heard, std::vector<std::wstring> capture)
        : heard(heard), capture(std::move(capture)) {}
    HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR id, IMMDevice** device) override
    {
        const std::wstring key = id ? id : L"";
        const bool isCapture = std::find(capture.begin(), capture.end(), key) != capture.end();
        const auto known = heard.find(key);
        if (!isCapture && known == heard.end()) {
            *device = nullptr;
            return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        }
        static Heard unused;   // capture endpoints record nothing
        *device = static_cast<IMMDevice*>(new Device(isCapture, isCapture ? unused : known->second));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow, DWORD, IMMDeviceCollection**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow, ERole, IMMDevice**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient*) override { return S_OK; }

private:
    std::map<std::wstring, Heard>& heard;
    std::vector<std::wstring> capture;
};

// One set of fake endpoints. Keep it alive until runLiveMix has returned: the devices record into `heard`.
struct Rig {
    std::map<std::wstring, Heard> heard;
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;

    Rig(std::vector<std::wstring> captureIds, const std::vector<std::wstring>& renderIds)
    {
        for (const auto& id : renderIds)
            heard[id];
        enumerator.Attach(new Enumerator(heard, std::move(captureIds)));
    }
};

} // namespace bj::fake
