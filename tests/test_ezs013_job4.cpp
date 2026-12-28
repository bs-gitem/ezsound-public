#include <windows.h>
#include <mmreg.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include "ezCaptureFormatJournal.h"
#include "ezEndpointPolicy.h"
#include "ezWorkerStop.h"
#include "ezAudioOperations.h"

using PT_HANDLE = void;
constexpr int OKAY = 0, NOT_OKAY = 1, IS_FALSE = 0, IS_TRUE = 1;
constexpr DWORD DFXG_SND_SERVER_KILL_THREAD_TIMEOUT_MSECS = 3000;
constexpr DWORD WorkerComplete = WAIT_OBJECT_0;
constexpr DWORD WorkerStuck = WAIT_TIMEOUT;
DWORD waitResult = WorkerComplete;
int waitCalls = 0, closes = 0, diagnostics = 0, frees = 0, restores = 0;

DWORD fakeWait(HANDLE handle, DWORD timeout)
{
    ++waitCalls;
    if (timeout == INFINITE)
        return WAIT_FAILED;
    if (waitResult != WorkerStuck && handle != reinterpret_cast<HANDLE>(1))
        return WaitForSingleObject(handle, timeout);
    return waitResult;
}

BOOL fakeClose(HANDLE handle)
{
    ++closes;
    return handle == reinterpret_cast<HANDLE>(1) || CloseHandle(handle);
}

namespace ez::trace { template<class... Args> void line(Args...) { ++diagnostics; } }

struct sndDevicesHdlType
{
    HANDLE captureFormatLock = nullptr;
    DWORD comOwnerThreadId = 0;   // 0: no thread owes a CoUninitialize
    // INSERT_STOP_FIELD
};
int sndDevicesRestoreDefaultDevice(PT_HANDLE*, int* status) { *status = 0; ++restores; return OKAY; }
int sndDevicesFree(PT_HANDLE*) { ++frees; return OKAY; }

struct AudioPassthruPrivate
{
    ~AudioPassthruPrivate();
    bool shutdownWorker();
    void registerCallback(void*);
    int killProcessingThread(int*);
    // INSERT_STOP_DECLARATION
    static inline bool s_workerAbandoned_ = false;
    sndDevicesHdlType s_sndDevices_;
    PT_HANDLE* hp_sndDevices_ = &s_sndDevices_;
    HANDLE hProcessingThread_ = reinterpret_cast<HANDLE>(1);
    ULONGLONG reportAt_ = 0;   // Public: stopWorker() clears it
    // INSERT_WORKER_FIELDS
    void mute(bool);
};

struct AudioPassthru
{
    AudioPassthruPrivate* data_ = new AudioPassthruPrivate;
    ~AudioPassthru();
};

#define WaitForSingleObject fakeWait
#define CloseHandle fakeClose
#define OutputDebugStringW(message) ((void)0)
using std::exchange;
// INSERT_WORKER
#undef OutputDebugStringW
#undef CloseHandle
#undef WaitForSingleObject

// INSERT_CALLBACK_STUB

bool checkTimeout()
{
    // Give the baseline's unexpected termination a deterministic failure exit.
    std::set_terminate([] { std::fputs("shutdown terminated with a stuck worker\n", stderr); std::_Exit(1); });
    waitCalls = closes = diagnostics = frees = restores = 0;
    waitResult = WorkerStuck;
    auto* owner = new AudioPassthru;
    auto* state = owner->data_;
    delete owner;
    const bool retained = waitCalls == 1 && closes == 0 && diagnostics == 1 &&
        frees == 0 && restores == 0 && state->stopRequested_.load() &&
        state->s_sndDevices_.stopAudioCaptureAndPlaybackLoop.load() == 1;
    // The test's stuck worker is simulated, so cleanup here is safe.
    waitResult = WorkerComplete;
    delete state;
    return retained;
}

DWORD WINAPI runWorker(void* arg)
{
    auto& state = *static_cast<AudioPassthruPrivate*>(arg);
    while (!state.stopRequested_.load() || !state.s_sndDevices_.stopAudioCaptureAndPlaybackLoop.load())
    {
        (void)state.mute_.load();
        SwitchToThread();
    }
    return 0;
}

bool checkStress()
{
    static_assert(std::is_same_v<decltype(AudioPassthruPrivate::stopRequested_), std::atomic<bool>>);
    static_assert(std::is_same_v<decltype(AudioPassthruPrivate::mute_), std::atomic<bool>>);
    static_assert(std::is_same_v<decltype(sndDevicesHdlType::stopAudioCaptureAndPlaybackLoop), std::atomic<int>>);
    constexpr int cycles = 1000;
    AudioPassthruPrivate state;
    for (int cycle = 0; cycle < cycles; ++cycle)
    {
        state.stopRequested_.store(false);
        state.s_sndDevices_.stopAudioCaptureAndPlaybackLoop.store(0);
        state.hProcessingThread_ = CreateThread(nullptr, 0, runWorker, &state, 0, nullptr);
        if (!state.hProcessingThread_)
            return false;
        for (int toggle = 0; toggle < 32; ++toggle)
            state.mute((toggle % 2) != 0);
        int timedOut = IS_FALSE;
        if (state.killProcessingThread(&timedOut) != OKAY || timedOut || state.hProcessingThread_ != nullptr)
            std::_Exit(1);
    }
    std::printf("%d start/stop cycles completed\n", cycles);
    return true;
}

struct Endpoint
{
    std::wstring id, name;
    bool active = true, engineCapture = false;
    ez::endpoint::Driver driver = ez::endpoint::Driver::unresolved;
};

bool snapshotWouldProbe(Endpoint e)
{
    // INSERT_PREFLIGHT
        return true;
    }
    return false;
}

bool checkIdentity()
{
    return snapshotWouldProbe({L"physical", L"TV (BEACN Mix Create)"}) &&
        !snapshotWouldProbe({L"usb", L"Renamed microphone"}) &&
        !snapshotWouldProbe({L"fx", L"Renamed output"}) &&
        !snapshotWouldProbe({L"unknown", L"External Speakers"}) &&
        !snapshotWouldProbe({L"physical", L"TV", false});
}

int main(int argc, char* argv[])
{
    if (argc != 2) return 2;
    const std::string test = argv[1];
    bool ok = false;
    if (test == "timeout") ok = checkTimeout();
    else if (test == "stress") ok = checkStress();
    else if (test == "identity") ok = checkIdentity();
    else return 2;
    std::printf("%s %s\n", argv[1], ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
