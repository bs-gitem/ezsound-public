// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-081: another app takes a device in exclusive mode. The REAL processTimer(), the REAL
// onSoundDeviceChange() and the REAL equalizer default rules run on a fake Windows. Opens no audio device.
// Run with tests/test_eq_exclusive.py, which inserts the engine code and plants the faults.
#include <atomic>
#include <string>
#include <vector>
#define NOMINMAX
#include <windows.h>
#include "ezAudioOperations.h"

#define main equalizerDefaultMain            // reuse its fake Windows (World, Fake, expect)
#include "test_equalizer_default.cpp"
#undef main

namespace engine {

// The worker thread and the engine start, as Windows would answer them.
struct Audio {
    bool exclusive = false;                  // another app holds a device: the engine cannot open it
    bool workerEnded = false;
    DWORD exitCode = 0;                      // 1 = the worker could not stop its own streams
    int reinits = 0;
    ULONGLONG now = 1000;                    // the monotonic clock, in milliseconds
} audio;

ULONGLONG fakeTick() { return audio.now; }

DWORD fakeWait(HANDLE, DWORD) { return audio.workerEnded ? WAIT_OBJECT_0 : WAIT_TIMEOUT; }
BOOL fakeExitCode(HANDLE, DWORD* code) { *code = audio.exitCode; return TRUE; }
BOOL fakeClose(HANDLE) { return TRUE; }
HANDLE fakeThread() { audio.workerEnded = false; return reinterpret_cast<HANDLE>(&audio); }
DWORD fakeConsole() { return 1; }

#undef WaitForSingleObject
#define WaitForSingleObject fakeWait
#define GetExitCodeThread fakeExitCode
#define CloseHandle fakeClose
#define CreateThread(a, b, c, d, e, f) fakeThread()
#define WTSGetActiveConsoleSessionId fakeConsole
#define GetTickCount64 fakeTick
#define TRANS(text) text

constexpr int OKAY = 0, NOT_OKAY = 1, IS_TRUE = 1, IS_FALSE = 0;
constexpr int SND_DEVICES_INIT_FOR_PROCESSING = 1, SND_DEVICES_DEVICE_OPERATION_COMPLETED = 0;
namespace ez { namespace trace { template <class... A> void line(const wchar_t*, A...) {} } }

struct Callback {
    virtual void onSoundDeviceChange(bool processing) = 0;
};

struct Handle {
    ::ez::audio::DeviceChangeGate deviceChangeGate;
    BOOL playbackDeviceIsUnavailable = FALSE;
    std::atomic<int> stopAudioCaptureAndPlaybackLoop{0};
};

int sndDevicesRestoreDefaultDevice(void*, int*) { return OKAY; }
int sndDevicesReInit(void*, int, int* real, int* enabled, int* status) {
    ++audio.reinits;
    *real = 1;
    *enabled = audio.exclusive ? IS_FALSE : IS_TRUE;
    *status = audio.exclusive ? 1 : SND_DEVICES_DEVICE_OPERATION_COMPLETED;
    return OKAY;
}

struct AudioPassthruPrivate {
    Handle s_sndDevices_;
    Callback* s_callback_ = nullptr;
    void* hp_sndDevices_ = nullptr;
    HANDLE hProcessingThread_ = NULL;
    DWORD ProcessingThreadID_ = 0;
    std::atomic<bool> stopRequested_{false};
    bool b_no_valid_snd_device_dialog_shown_ = false;
    ULONGLONG reportAt_ = 0;

    bool prepareWorker() { return true; }
    int processTimer();
    bool isPlaybackDeviceAvailable() { return !s_sndDevices_.playbackDeviceIsUnavailable; }
    std::vector<int> getSoundDevices(bool) { return {}; }
};

// INSERT_PROCESS_TIMER

// The window side: only what onSoundDeviceChange() touches.
struct Text {
    std::string value;
    Text& operator=(const char* text) { value = text; return *this; }
    bool isEmpty() const { return value.empty(); }
};
struct FxModel {
    bool power = false;
    int messages = 0;
    static FxModel& getModel() { static FxModel model; return model; }
    bool getPowerState() const { return power; }
    void setPowerState(bool on) { power = on; }
    int getSelectedOutputIndex() { return 0; }
    void pushMessage(const Text&) { ++messages; }
    void notifyOutputError() {}
};
struct Icon {
    void setStatus(bool, bool) {}
    void setIcon(bool, bool) {}
};
struct ScopedLock {
    explicit ScopedLock(int) {}
};
namespace DeviceConfig { void updateDeviceConfigs(int, const std::vector<int>&) {} }

struct FxController : Callback {
    AudioPassthruPrivate* audio_passthru_ = nullptr;
    DWORD session_id_ = 1;
    int lock_ = 0, settings_ = 0;
    bool output_devices_changed_ = false, playback_device_available_ = true;
    std::vector<int> output_devices_;
    Text output_error_;
    Icon* system_tray_view_ = nullptr;
    Icon* main_window_ = nullptr;
    void updateOutputs(const std::vector<int>&) { output_error_ = ""; }   // a usable stored output
    void powerOn(bool) {}
    void onSoundDeviceChange(bool processing) override;
};

// INSERT_DEVICE_CHANGE

// Power on, and the two timers, in the order of the app.
struct App {
    World world;
    Fake backend{world, 1};
    EqualizerDefault equalizer{backend};
    std::unique_ptr<AudioPassthruPrivate> passthru;
    FxController controller;
    Stop ended = Stop::no;

    void powerOnPressed() {
        passthru = std::make_unique<AudioPassthruPrivate>();
        passthru->s_callback_ = &controller;
        controller.audio_passthru_ = passthru.get();
        FxModel::getModel().setPowerState(true);
        expect(equalizer.take(L"fx").empty(), "take failed");
        passthru->s_sndDevices_.deviceChangeGate.notify();     // Windows reports the new default
    }
    void tick() {
        audio.now += 100;                                       // the controller timer
        if (!passthru) return;
        passthru->processTimer();
        const auto why = equalizer.watch(FxModel::getModel().getPowerState(), [this] {
            controller.audio_passthru_ = nullptr;
            passthru.reset();
        });
        if (why != Stop::no) ended = why;
    }
    void ticks(int count) { while (count--) tick(); }
    bool cleanStop() const { return ended == Stop::engineOff && !passthru && !equalizer.held() && world.clean(); }
    bool running() const { return passthru && equalizer.held() && world.def[0] == L"fx"; }
};

void start() {
    audio = {};
    FxModel::getModel() = {};
}

// The real output, or the FxSound device, is taken before the engine opens it.
void atPowerOn() {
    start();
    App app;
    audio.exclusive = true;
    app.powerOnPressed();
    app.ticks(3);
    expect(app.cleanStop() && FxModel::getModel().messages == 1, "at Power on: no clean stop");
    expect(audio.reinits == 1, "at Power on: the engine start was repeated");

    audio.exclusive = false;                                    // the other app is gone
    app.ended = Stop::no;
    app.powerOnPressed();
    app.ticks(50);
    expect(app.running(), "after exclusive use: Power on does not work again without a restart");
}

// Taken while the equalizer runs. The worker ends with exit 1 or 0.
void whileRunning(DWORD exitCode) {
    start();
    App app;
    app.powerOnPressed();
    app.ticks(3);
    expect(app.running(), "the engine did not start");
    audio.exclusive = true;
    audio.workerEnded = true;
    audio.exitCode = exitCode;
    app.ticks(15);
    expect(app.cleanStop(), "taken while running, worker exit " + std::to_string(exitCode) + ": no clean stop");
}

// A device notice is pending: the engine tries again by itself and the equalizer stays on.
void noticePending() {
    start();
    App app;
    app.powerOnPressed();
    app.ticks(3);
    audio.workerEnded = true;
    audio.exitCode = 1;
    app.passthru->s_sndDevices_.deviceChangeGate.notify();
    app.ticks(5);
    expect(app.running() && audio.reinits == 2, "notice pending: the engine did not come back");
}

// An unplug: the stream dies first, and Windows sends the notice 300 ms later.
void noticeLater() {
    start();
    App app;
    app.powerOnPressed();
    app.ticks(3);
    audio.workerEnded = true;
    audio.exitCode = 1;
    app.ticks(3);
    if (app.passthru) app.passthru->s_sndDevices_.deviceChangeGate.notify();   // gone when it reported too early
    app.ticks(20);
    expect(app.running() && audio.reinits == 2 && FxModel::getModel().messages == 0,
           "notice after 300 ms: the engine did not come back with the equalizer on");
}

// No notice: nothing before one second has passed, then one report.
void noNotice() {
    start();
    App app;
    app.powerOnPressed();
    app.ticks(3);
    audio.workerEnded = true;
    audio.exitCode = 1;
    app.ticks(10);                              // the failure is seen on the first tick; 900 ms pass after it
    expect(app.running() && FxModel::getModel().messages == 0, "no notice: reported before the wait");
    for (int i = 0; app.passthru && i < 50; ++i) {   // the engine alone, so a second report would show
        audio.now += 100;
        app.passthru->processTimer();
    }
    expect(FxModel::getModel().messages == 1, "no notice: not exactly one report");
    app.tick();
    expect(app.cleanStop(), "no notice: no clean stop after the report");
}

// Without a new notice a failed start is not repeated, even while the timer keeps running.
void noTightRetry() {
    start();
    App app;
    audio.exclusive = true;
    app.powerOnPressed();
    for (int i = 0; i < 100; ++i) app.passthru->processTimer();
    expect(audio.reinits == 1, "tight retry loop");
}

} // namespace engine

int main() {
    engine::atPowerOn();
    engine::whileRunning(1);
    engine::whileRunning(0);
    engine::noticePending();
    engine::noticeLater();
    engine::noNotice();
    engine::noTightRetry();
    if (!bad) std::printf("PASS equalizer exclusive use\n");
    return bad;
}
