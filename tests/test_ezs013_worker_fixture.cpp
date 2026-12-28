#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <future>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include "ezWorkerStop.h"
#include "ezAudioOperations.h"

using PT_HANDLE = void;
constexpr int OKAY = 0, NOT_OKAY = 1, IS_FALSE = 0, IS_TRUE = 1;
constexpr int SND_DEVICES_STOP_CAPTURE = 7;
constexpr int SND_DEVICES_DEVICE_OPERATION_COMPLETED = 0;
constexpr int SND_DEVICES_SET_MASTER_VOLUME_FAILED = -44, SND_DEVICES_DEVICE_SET_FORMAT_FAILED = -36;
constexpr DWORD DFXG_SND_SERVER_KILL_THREAD_TIMEOUT_MSECS = 3000, DFXG_SND_SERVER_KILL_THREAD_WAIT_PER_LOOP_MSECS = 50;
using namespace std::chrono_literals;
std::atomic<bool> joining{false};
int frees = 0, registryReads = 0, playbackRestores = 0, formatRestores = 0;
HRESULT playbackRestoreResult = S_OK;
std::future<void>* worker = nullptr;

struct FakeAudioObject { void Release() {} };
struct sndDevicesHdlType
{
    std::atomic<int> stopAudioCaptureAndPlaybackLoop{0};
    std::atomic<bool> ignoreVolumeCallbacks{false};
    HANDLE captureFormatLock = nullptr;
    DWORD comOwnerThreadId = 0;   // 0: no thread owes a CoUninitialize
    FakeAudioObject *pAudioCaptureLoopback = nullptr, *pAudioClientCapture = nullptr;
    FakeAudioObject *pAudioClientPlaybackRender = nullptr, *pAudioClientPlayback = nullptr;
};

#define SAFE_RELEASE(p) do { if (p) { p->Release(); p = nullptr; } } while (false)
#define PT_DECLSPEC
namespace ez { namespace trace { template<class... Args> void line(Args...) {} } }
int sndDevicesStartStopCapture(PT_HANDLE*, int) { return OKAY; }
int sndDevicesFree(PT_HANDLE*) { ++frees; return OKAY; }
int sndDeviceReadFromRegistry(...) { ++registryReads; return NOT_OKAY; }
int sndDevices_ReleaseAllAudioObjects(PT_HANDLE*) { return OKAY; }
HRESULT sndDevicesRestorePlaybackSettings(sndDevicesHdlType*) { ++playbackRestores; return playbackRestoreResult; }
HRESULT sndDevicesRestoreCaptureFormat(sndDevicesHdlType*) { ++formatRestores; return S_OK; }

DWORD fakeWait(HANDLE, DWORD time)
{
    joining = true;
    return worker->wait_for(std::chrono::milliseconds(time)) == std::future_status::ready
        ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}

BOOL fakeExit(HANDLE, DWORD* exit)
{
    *exit = worker->wait_for(0ms) == std::future_status::ready ? 0 : STILL_ACTIVE;
    return TRUE;
}

BOOL fakeClose(HANDLE) { return TRUE; }
void fakeSleep(DWORD) {}

#ifdef EZS013_BASELINE
int sndDevicesRestoreDefaultDevice(PT_HANDLE*, int*) { return OKAY; }
#else
// INSERT_RESTORE
#endif

struct AudioPassthruPrivate
{
    ~AudioPassthruPrivate();
    int killProcessingThread(int* timedOut);
    bool shutdownWorker();
    int stopWorker(int* timedOut);
    void mute(bool value);

    HANDLE hProcessingThread_ = reinterpret_cast<HANDLE>(1);
    sndDevicesHdlType s_sndDevices_;
    PT_HANDLE* hp_sndDevices_ = &s_sndDevices_;
    static inline bool s_workerAbandoned_ = false;
    ULONGLONG reportAt_ = 0;   // Public: stopWorker() clears it
    // INSERT_FIELDS
};

#define OutputDebugStringW(message) ((void)0)
#define WaitForSingleObject fakeWait
#define GetExitCodeThread fakeExit
#define CloseHandle fakeClose
#define Sleep fakeSleep
// INSERT_WORKER
#undef WaitForSingleObject
#undef GetExitCodeThread
#undef CloseHandle
#undef Sleep

bool test07_owner_waits_for_worker()
{
    joining = false;
    std::promise<void> release;
    auto latch = release.get_future();
    auto running = std::async(std::launch::async, [&] { latch.wait(); });
    worker = &running;
    auto owner = std::async(std::launch::async, [] {
        auto* state = new AudioPassthruPrivate;
#ifdef EZS013_BASELINE
        delete state;
#else
        if (state->shutdownWorker())
            delete state;
#endif
    });
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (!joining && owner.wait_for(0ms) != std::future_status::ready &&
           std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    const bool blocked = joining && owner.wait_for(0ms) == std::future_status::timeout;
    release.set_value();
    owner.get();
    return blocked && frees == 1;
}

#ifndef EZS013_BASELINE
bool test08_atomic_stop_and_mute()
{
    auto* owner = new AudioPassthruPrivate;
    static_assert(std::is_same<decltype(owner->mute_), std::atomic<bool>>::value, "mute must be atomic");
    static_assert(std::is_same<decltype(owner->stopRequested_), std::atomic<bool>>::value, "stop must be atomic");
    std::atomic<unsigned> iterations{0};
    auto running = std::async(std::launch::async, [&] {
        while (!owner->stopRequested_.load())
        {
            (void)owner->mute_.load();
            ++iterations;
        }
    });
    worker = &running;
    while (!iterations)
        std::this_thread::yield();
    for (int i = 0; i < 10000; ++i)
        owner->mute(i % 2 == 0);
    int timedOut = IS_FALSE;
    const bool clean = owner->killProcessingThread(&timedOut) == OKAY && !timedOut;
    // Leave the worker joinable on a slow build machine. The destructor joins it.
    delete owner;
    return clean && iterations > 0;
}

bool test22_unreadable_route_keys_do_not_block_cleanup()
{
    registryReads = playbackRestores = formatRestores = frees = 0;
    auto* owner = new AudioPassthruPrivate;
    owner->hProcessingThread_ = nullptr;
    playbackRestoreResult = E_ACCESSDENIED;
    delete owner;
    return registryReads == 0 && playbackRestores == 1 && formatRestores == 1 && frees == 1;
}
#endif

int main()
{
    const bool lifetime = test07_owner_waits_for_worker();
    std::printf("07 %s\n", lifetime ? "PASS" : "FAIL");
#ifdef EZS013_BASELINE
    return lifetime ? 0 : 1;
#else
    const bool atomic = test08_atomic_stop_and_mute();
    const bool cleanup = test22_unreadable_route_keys_do_not_block_cleanup();
    std::printf("08 %s\n22 %s\n", atomic ? "PASS" : "FAIL", cleanup ? "PASS" : "FAIL");
    return lifetime && atomic && cleanup ? 0 : 1;
#endif
}
