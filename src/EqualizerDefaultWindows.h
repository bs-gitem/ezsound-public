// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "EZEdition.h"
#include "DevicePicker.h"
#include "EqualizerDefault.h"
// These headers use std::min. The ezroute sources build with NOMINMAX; this file is part of a unit that does not.
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max
#include "ezroute/DurableFile.h"
#include "ezroute/Watchdog.h"
#include "ezroute/WindowsSessions.h"
#pragma pop_macro("max")
#pragma pop_macro("min")
#include <objbase.h>
#include <mmreg.h>
#include <functional>
#include "PolicyConfig.h"   // engine/audiopassthru/include: IPolicyConfigVista

// The Windows part of EqualizerDefault: Core Audio defaults, the journal file and the watchdog process.
namespace ez::eqdefault {

inline constexpr const wchar_t* watchdogMode = L"--equalizer-watchdog";

class WindowsBackend final : public Backend {
public:
    explicit WindowsBackend(DWORD lockWaitMs = 1000) : lockWait(lockWaitMs) {}

    std::shared_ptr<void> lock() override {
        const auto mutex = CreateMutexW(nullptr, FALSE, L"Local\\EZSoundEqualizerDefault");
        if (!mutex) return {};
        const auto got = WaitForSingleObject(mutex, lockWait);
        if (got != WAIT_OBJECT_0 && got != WAIT_ABANDONED) { CloseHandle(mutex); return {}; }
        return std::shared_ptr<void>(mutex, [](void* held) { ReleaseMutex(held); CloseHandle(held); });
    }
    bool readDefault(Role role, std::wstring& id) override {
        id.clear();
        const Com com;
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices;
        Microsoft::WRL::ComPtr<IMMDevice> device;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
            return false;
        const auto found = devices->GetDefaultAudioEndpoint(eRender, windowsRole(role), &device);
        if (found == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return true;
        LPWSTR raw = nullptr;
        if (FAILED(found) || FAILED(device->GetId(&raw)) || !raw) return false;
        id = raw;
        CoTaskMemFree(raw);
        return true;
    }
    bool setDefault(Role role, const std::wstring& id) override {
        const Com com;
        Microsoft::WRL::ComPtr<IPolicyConfigVista> policy;
        return SUCCEEDED(CoCreateInstance(__uuidof(CPolicyConfigVistaClient), nullptr, CLSCTX_ALL,
                             __uuidof(IPolicyConfigVista), reinterpret_cast<void**>(policy.GetAddressOf()))) &&
               SUCCEEDED(policy->SetDefaultEndpoint(id.c_str(), windowsRole(role)));
    }
    bool isFxSound(const std::wstring& id) override {
        return endpoint::routeDriver(id.c_str()) == endpoint::Driver::fxSound;
    }
    bool fxSoundActive() override {
        for (const auto& e : route::snapshot().endpoints)
            if (e.active && e.driver == endpoint::Driver::fxSound) return true;
        return false;
    }
    bool activeOutput(const std::wstring& id) override {
        for (const auto& d : devices::WindowsStore().outputs())
            if (d.id == juce::String(id.c_str())) return d.active;
        return false;
    }
    bool usableOutput(const std::wstring& id) override {
        for (const auto& d : devices::WindowsStore().outputs())
            if (d.id == juce::String(id.c_str())) return devices::outputRefusal(d).isEmpty();
        return false;
    }
    std::wstring otherOutput() override {
        std::wstring id;
        if (readDefault(Role::communications, id) && usableOutput(id)) return id;
        for (const auto& d : devices::WindowsStore().outputs())
            if (devices::outputRefusal(d).isEmpty()) return d.id.toWideCharPointer();
        return {};
    }
    std::wstring pageOutput() override {
        return devices::WindowsStore().storedOutput().toWideCharPointer();
    }
    void savePageOutput(const std::wstring& id) override {
        devices::WindowsStore store;
        devices::Picker(store).selectOutput(juce::String(id.c_str()));
    }
    Found readJournal(std::string& bytes) override {
        const auto file = journalFile();
        if (!file.exists()) return Found::none;
        juce::FileInputStream in(file);
        if (!in.openedOk()) return Found::unreadable;
        char buffer[4097];                                  // one more than decode() accepts
        const auto read = in.read(buffer, static_cast<int>(sizeof(buffer)));
        if (read < 0) return Found::unreadable;
        bytes.assign(buffer, static_cast<size_t>(read));
        return Found::yes;
    }
    bool writeJournal(const std::string& bytes) override {
        const auto file = journalFile();
        return file.getParentDirectory().createDirectory().wasOk() &&
               ownaudio::wasapi::writeFileDurably(file.getFullPathName().toWideCharPointer(), bytes);
    }
    bool removeJournal() override { return journalFile().deleteFile(); }
    Owner self() override {
        return {GetCurrentProcessId(), ownaudio::processCreated(GetCurrentProcess())};
    }
    bool alive(const Owner& owner) override {
        const auto process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, owner.pid);
        if (!process) return false;                         // our own processes can always be opened
        const bool same = WaitForSingleObject(process, 0) == WAIT_TIMEOUT &&
                          ownaudio::processCreated(process) == owner.created;
        CloseHandle(process);
        return same;
    }
    bool startWatchdog() override {
        if (watchdog && watchdog->alive()) return true;
        try {
            watchdog = std::make_unique<ownaudio::wasapi::Watchdog>(watchdogMode);
            if (watchdog->start() == ownaudio::WatchdogStart::ready) return true;
        } catch (const std::exception&) {}
        watchdog.reset();
        return false;
    }
    void dismissWatchdog() override {
        if (watchdog) watchdog->dismiss();
        watchdog.reset();
    }

private:
    struct Com {
        const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Com() { if (SUCCEEDED(result)) CoUninitialize(); }
    };
    static ERole windowsRole(Role role) {
        return role == Role::console ? eConsole : role == Role::multimedia ? eMultimedia : eCommunications;
    }
    static juce::File journalFile() { return ::ezs::dataFolder().getChildFile("equalizer-default.journal"); }

    const DWORD lockWait;
    std::unique_ptr<ownaudio::wasapi::Watchdog> watchdog;
};

// The one instance of this process.
inline EqualizerDefault& windowsDefault() {
    static WindowsBackend backend;
    static EqualizerDefault equalizer(backend);
    return equalizer;
}

// The id of the driver's playback endpoint, by driver identity. Empty = none is active.
inline std::wstring fxSoundOutput() {
    for (const auto& e : route::snapshot().endpoints)
        if (e.active && e.driver == endpoint::Driver::fxSound) return e.id;
    return {};
}

// For EqualizerDriverSetup, on its worker thread. `install` starts the helper and waits for it. No COM apartment
// is held around it: the Windows prompt needs its own.
inline int keepOutputsAroundInstall(const std::function<int()>& install) {
    WindowsBackend backend;
    return EqualizerDefault(backend).keepOutputs(install, [] { Sleep(250); });
}

// `ezSound.exe --equalizer-watchdog parent ready dismiss:retire`
inline int watchdogMain(const wchar_t* parent, const wchar_t* ready, const wchar_t* stopEvents) {
    return ownaudio::wasapi::watchdogChild(parent, ready, stopEvents, [] {
        WindowsBackend backend(10000);
        return EqualizerDefault(backend).recoverAtStartup(true);
    });
}

} // namespace ez::eqdefault
