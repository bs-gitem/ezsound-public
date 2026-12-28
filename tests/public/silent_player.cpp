// SPDX-License-Identifier: AGPL-3.0-or-later
// Each GUID is a separate WASAPI session. NOPERSIST matches tests/silent_session.py.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <memory>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;

static void check(HRESULT result) {
    if (FAILED(result)) throw result;
}

struct Stream {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    UINT32 capacity = 0;

    Stream(IMMDevice* device, const wchar_t* gain, bool muted) {
        check(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(client.GetAddressOf())));
        WAVEFORMATEX* raw = nullptr;
        check(client->GetMixFormat(&raw));
        const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(raw, CoTaskMemFree);
        GUID session;
        check(CoCreateGuid(&session));
        // Read the level as soon as the session exists. Initialize can take long on a Bluetooth output,
        // and EZ Sound may set the level in that time.
        ComPtr<IAudioSessionManager> manager;
        check(device->Activate(__uuidof(IAudioSessionManager), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(manager.GetAddressOf())));
        ComPtr<ISimpleAudioVolume> volume;
        check(manager->GetSimpleAudioVolume(&session, FALSE, &volume));
        float level = -1;
        check(volume->GetMasterVolume(&level));
        std::printf("start level=%.3f\n", level);
        std::fflush(stdout);
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST,
                                 1000000, 0, format.get(), &session));
        if (wcscmp(gain, L"fresh") != 0) {
            check(volume->SetMasterVolume(static_cast<float>(wcstod(gain, nullptr)), nullptr));
            check(volume->SetMute(muted, nullptr));
        }
        check(client->GetService(IID_PPV_ARGS(&render)));
        check(client->GetBufferSize(&capacity));
    }

    void fill() {
        UINT32 queued = 0;
        check(client->GetCurrentPadding(&queued));
        if (queued >= capacity) return;
        BYTE* buffer = nullptr;
        const UINT32 frames = capacity - queued;
        check(render->GetBuffer(frames, &buffer));
        check(render->ReleaseBuffer(frames, AUDCLNT_BUFFERFLAGS_SILENT));
    }
};

static void play(int argc, wchar_t** argv) {
    if (argc < 5) throw std::invalid_argument("usage: player sessions gain|fresh mute endpoint|default [...]");
    const int count = _wtoi(argv[1]);
    if (count < 1 || count > 2) throw std::invalid_argument("sessions must be 1 or 2");

    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)));
    std::vector<Stream> streams;
    for (int i = 4; i < argc; ++i) {
        ComPtr<IMMDevice> device;
        if (wcscmp(argv[i], L"default") == 0)
            check(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device));
        else
            check(enumerator->GetDevice(argv[i], &device));
        for (int n = 0; n < count; ++n)
            streams.emplace_back(device.Get(), argv[2], wcscmp(argv[3], L"1") == 0);
    }
    for (auto& stream : streams) {
        stream.fill();
        check(stream.client->Start());
    }
    // The parent holds this pipe open. Closing it also stops the player if the runner exits.
    const HANDLE parent = GetStdHandle(STD_INPUT_HANDLE);
    while (PeekNamedPipe(parent, nullptr, 0, nullptr, nullptr, nullptr)) {
        for (auto& stream : streams) stream.fill();
        Sleep(10);
    }
}

int wmain(int argc, wchar_t** argv) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init)) return 2;
    int status = 0;
    try {
        play(argc, argv);
    } catch (HRESULT result) {
        std::fprintf(stderr, "WASAPI HRESULT 0x%08lx\n", static_cast<unsigned long>(result));
        status = 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        status = 2;
    }
    CoUninitialize();
    return status;
}
