// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <wrl.h>
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace ez::ownaudio::wasapi {
inline constexpr unsigned captureRate = 48000;
using Microsoft::WRL::ComPtr;

struct Error : std::runtime_error {
    HRESULT code;
    Error(const char* operation, HRESULT hr) : std::runtime_error(operation), code(hr) {}
};
inline void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) throw Error(operation, hr);
}
inline void win(BOOL ok, const char* operation) {
    if (!ok) throw Error(operation, HRESULT_FROM_WIN32(GetLastError()));
}

struct HandleCloser {
    void operator()(void* handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, HandleCloser>;
inline Handle requireHandle(HANDLE handle, const char* operation) {
    win(handle && handle != INVALID_HANDLE_VALUE, operation);
    return Handle(handle);
}

class Apartment {
public:
    Apartment() { check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx"); }
    ~Apartment() { CoUninitialize(); }
    Apartment(const Apartment&) = delete;
    Apartment& operator=(const Apartment&) = delete;
};

inline ComPtr<IMMDeviceEnumerator> enumerator() {
    ComPtr<IMMDeviceEnumerator> result;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(result.GetAddressOf())), "MMDeviceEnumerator");
    return result;
}

inline ComPtr<IMMDevice> defaultRender(IMMDeviceEnumerator* devices) {
    ComPtr<IMMDevice> device;
    check(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, device.GetAddressOf()),
          "GetDefaultAudioEndpoint");
    return device;
}

inline GUID newGuid(const char* operation) {
    GUID session{};
    check(CoCreateGuid(&session), operation);
    return session;
}

inline std::wstring deviceId(IMMDevice* device) {
    LPWSTR id = nullptr;
    check(device->GetId(&id), "IMMDevice::GetId");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(id, CoTaskMemFree);
    return id;
}

inline ComPtr<IMMDevice> getDevice(IMMDeviceEnumerator* devices, const std::wstring& id) {
    ComPtr<IMMDevice> device;
    check(devices->GetDevice(id.c_str(), device.GetAddressOf()), "IMMDeviceEnumerator::GetDevice");
    return device;
}

inline ComPtr<IMMDevice> secondRender(IMMDeviceEnumerator* devices, const std::wstring& original) {
    ComPtr<IMMDeviceCollection> active;
    check(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, active.GetAddressOf()),
          "EnumAudioEndpoints");
    UINT count = 0;
    check(active->GetCount(&count), "GetCount(endpoints)");
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> device;
        check(active->Item(index, device.GetAddressOf()), "Item(endpoint)");
        if (deviceId(device.Get()) != original) return device;
    }
    return {};
}

template<class T>
ComPtr<T> activate(IMMDevice* device) {
    ComPtr<T> result;
    check(device->Activate(__uuidof(T), CLSCTX_ALL, nullptr,
                           reinterpret_cast<void**>(result.GetAddressOf())), "IMMDevice::Activate");
    return result;
}

class Activation final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
    Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        ComPtr<IUnknown> object;
        HRESULT result = E_FAIL;
        status = operation->GetActivateResult(&result, object.GetAddressOf());
        if (SUCCEEDED(status)) status = result;
        if (SUCCEEDED(status)) status = object.As(&client);
        SetEvent(event.get());
        return S_OK;
    }

    ComPtr<IAudioClient> start(DWORD pid) {
        event = requireHandle(CreateEventW(nullptr, TRUE, FALSE, nullptr), "activation event");
        parameters.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        parameters.ProcessLoopbackParams.TargetProcessId = pid;
        parameters.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
        variant.vt = VT_BLOB;
        variant.blob.cbSize = sizeof(parameters);
        variant.blob.pBlobData = reinterpret_cast<BYTE*>(&parameters);
        ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
        check(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                          __uuidof(IAudioClient), &variant, this,
                                          operation.GetAddressOf()), "ActivateAudioInterfaceAsync");
        if (WaitForSingleObject(event.get(), 5000) != WAIT_OBJECT_0)
            throw Error("process loopback activation wait", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        check(status, "process loopback GetActivateResult");
        return client;
    }

private:
    Handle event;
    AUDIOCLIENT_ACTIVATION_PARAMS parameters{};
    PROPVARIANT variant{};
    HRESULT status = E_FAIL;
    ComPtr<IAudioClient> client;
};

inline ComPtr<IAudioClient> processClient(DWORD pid) {
    auto activation = Microsoft::WRL::Make<Activation>();
    if (!activation) throw std::bad_alloc();
    return activation->start(pid);
}

inline WAVEFORMATEX format(unsigned sampleRate, bool floating) {
    WAVEFORMATEX result{};
    result.wFormatTag = floating ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
    result.nChannels = 2;
    result.nSamplesPerSec = sampleRate;
    result.wBitsPerSample = floating ? 32 : 16;
    result.nBlockAlign = static_cast<WORD>(result.nChannels * result.wBitsPerSample / 8);
    result.nAvgBytesPerSec = result.nSamplesPerSec * result.nBlockAlign;
    return result;
}

inline constexpr DWORD convertFlags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

class Capture {
public:
    // Probe float first to preserve precision at 0.001. Use a fresh client
    // for every attempt and record the actual capture format.
    Capture(DWORD pid, IMMDevice* endpoint = nullptr, bool float48Only = false) {
        HRESULT hr = E_FAIL;
        for (const auto& candidate : {format(captureRate, true), format(captureRate, false), format(44100, false)}) {
            client_ = endpoint ? activate<IAudioClient>(endpoint) : processClient(pid);
            event_ = requireHandle(CreateEventW(nullptr, FALSE, FALSE, nullptr), "capture event");
            hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, convertFlags |
                                     AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                     0, 0, &candidate, nullptr);
            if (SUCCEEDED(hr)) format_ = candidate;
            if (SUCCEEDED(hr) || float48Only) break;
        }
        check(hr, "initialize loopback capture");
        check(client_->SetEventHandle(event_.get()), "capture SetEventHandle");
        check(client_->GetService(IID_PPV_ARGS(service_.GetAddressOf())), "get capture service");
        check(client_->Start(), "start capture");
    }
    ~Capture() { client_->Stop(); }
    unsigned sampleRate() const { return format_.nSamplesPerSec; }
    unsigned bits() const { return format_.wBitsPerSample; }

    template<class Receive>
    void drain(Receive receive) {
        UINT32 pending = 0;
        for (;;) {
            check(service_->GetNextPacketSize(&pending), "capture GetNextPacketSize");
            if (!pending) break;
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 devicePosition = 0, timestamp = 0;
            check(service_->GetBuffer(&data, &frames, &flags, &devicePosition, &timestamp),
                  "capture GetBuffer");
            try {
                receive(data, frames, flags, timestamp, format_);
            } catch (...) {
                service_->ReleaseBuffer(frames);
                throw;
            }
            check(service_->ReleaseBuffer(frames), "capture ReleaseBuffer");
        }
    }

private:
    Handle event_;
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioCaptureClient> service_;
    WAVEFORMATEX format_{};
};

inline std::array<float, 2> sample(const BYTE* data, unsigned frame, DWORD flags,
                                   const WAVEFORMATEX& fmt) {
    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) return {};
    if (!data) throw Error("capture packet has no data", E_POINTER);
    if (fmt.wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        const auto* s = reinterpret_cast<const float*>(data) + 2 * frame;
        if (!std::isfinite(s[0]) || !std::isfinite(s[1]))
            throw Error("non-finite capture sample", E_FAIL);
        return {s[0], s[1]};
    }
    const auto* pcm = reinterpret_cast<const std::int16_t*>(data) + 2 * frame;
    return {pcm[0] / 32768.f, pcm[1] / 32768.f};
}

class Render {
public:
    Render(IMMDevice* device, const GUID& session, bool exclusive, unsigned sampleRate = captureRate)
        : exclusive_(exclusive) {
        constexpr REFERENCE_TIME duration = 400000; // 40 ms requested
        client_ = activate<IAudioClient>(device);
        fmt_ = format(sampleRate, !exclusive);
        const auto mode = exclusive ? AUDCLNT_SHAREMODE_EXCLUSIVE : AUDCLNT_SHAREMODE_SHARED;
        if (exclusive) {
            HRESULT supported = client_->IsFormatSupported(mode, &fmt_, nullptr);
            if (supported != S_OK) {
                fmt_ = format(44100, false);
                supported = client_->IsFormatSupported(mode, &fmt_, nullptr);
            }
            if (supported != S_OK)
                throw Error("exclusive PCM format", FAILED(supported) ? supported : AUDCLNT_E_UNSUPPORTED_FORMAT);
        }
        const DWORD flags = exclusive ? 0 : (convertFlags | AUDCLNT_STREAMFLAGS_NOPERSIST);
        check(client_->Initialize(mode, flags, duration, 0, &fmt_, &session), "initialize render");
        check(client_->GetBufferSize(&capacity_), "render GetBufferSize");
        check(client_->GetService(IID_PPV_ARGS(service_.GetAddressOf())), "get render service");
    }
    ~Render() { if (started_) client_->Stop(); }

    UINT32 padding() {
        UINT32 value = 0;
        check(client_->GetCurrentPadding(&value), "render GetCurrentPadding");
        return value;
    }

    HRESULT tryPadding(UINT32& value) noexcept { return client_->GetCurrentPadding(&value); }

    UINT32 defaultPeriodFrames() {
        REFERENCE_TIME period = 0;
        check(client_->GetDevicePeriod(&period, nullptr), "GetDevicePeriod");
        return static_cast<UINT32>((period * fmt_.nSamplesPerSec + 9999999) / 10000000);
    }

    template<class Supply>
    HRESULT tryFillBlock(Supply supply, UINT32 target, UINT32& frames) noexcept {
        frames = 0;
        UINT32 queued = 0;
        const auto paddingResult = tryPadding(queued);
        if (FAILED(paddingResult)) return paddingResult;
        target = std::min(target, capacity_);
        if (queued >= target) return S_OK;

        frames = target - queued;
        BYTE* data = nullptr;
        const auto acquire = service_->GetBuffer(frames, &data);
        if (FAILED(acquire)) return acquire;
        const auto ready = supply(data, frames);
        const auto release = service_->ReleaseBuffer(frames, ready ? 0 : AUDCLNT_BUFFERFLAGS_SILENT);
        return ready ? release : E_FAIL;
    }

    template<class Supply>
    UINT32 fillBlock(Supply supply, bool queueFull = false) {
        const auto queued = padding();
        const auto target = queueFull ? capacity_ : std::min<UINT32>(capacity_, fmt_.nSamplesPerSec / 50);
        if (queued >= target) return 0;
        const UINT32 frames = target - queued;
        BYTE* data = nullptr;
        check(service_->GetBuffer(frames, &data), "render GetBuffer");
        try { supply(data, frames); }
        catch (...) {
            service_->ReleaseBuffer(frames, AUDCLNT_BUFFERFLAGS_SILENT);
            throw;
        }
        check(service_->ReleaseBuffer(frames, 0), "render ReleaseBuffer");
        return frames;
    }

    template<class Supply>
    UINT32 fill(Supply supply, bool queueFull = false) {
        return fillBlock([&](BYTE* data, UINT32 frames) {
            for (UINT32 i = 0; i < frames; ++i) {
                const auto frame = supply(fmt_.nSamplesPerSec);
                for (unsigned ch = 0; ch < 2; ++ch) {
                    if (exclusive_)
                        reinterpret_cast<std::int16_t*>(data)[2 * i + ch] =
                            static_cast<std::int16_t>(std::lround(frame[ch] * 32768));
                    else
                        reinterpret_cast<float*>(data)[2 * i + ch] = frame[ch];
                }
            }
        }, queueFull);
    }

    void start() {
        check(client_->Start(), "start render");
        started_ = true;
    }

    UINT64 position() {
        ComPtr<IAudioClock> clock;
        check(client_->GetService(IID_PPV_ARGS(clock.GetAddressOf())), "get render clock");
        UINT64 value = 0;
        check(clock->GetPosition(&value, nullptr), "render clock GetPosition");
        return value;
    }

private:
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioRenderClient> service_;
    WAVEFORMATEX fmt_{};
    UINT32 capacity_ = 0;
    bool exclusive_;
    bool started_ = false;
};

inline ComPtr<ISimpleAudioVolume> sessionVolume(IMMDevice* device, DWORD target) {
    auto manager = activate<IAudioSessionManager2>(device);
    ComPtr<IAudioSessionEnumerator> sessions;
    check(manager->GetSessionEnumerator(sessions.GetAddressOf()), "GetSessionEnumerator");
    int count = 0;
    check(sessions->GetCount(&count), "GetCount(sessions)");
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> scoped;
        check(sessions->GetSession(i, control.GetAddressOf()), "GetSession");
        check(control.As(&scoped), "IAudioSessionControl2");
        DWORD pid = 0;
        if (scoped->GetProcessId(&pid) != S_OK || pid != target) continue;
        AudioSessionState state{};
        check(control->GetState(&state), "GetState");
        if (state != AudioSessionStateActive) continue;
        ComPtr<ISimpleAudioVolume> volume;
        check(control.As(&volume), "ISimpleAudioVolume from child session");
        return volume;
    }
    return {};
}
}
