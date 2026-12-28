// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WindowsSessions.h"
#include "Watchdog.h"
#include "RenderBuffer.h"
#include "EngineGuard.h"
#include "ezEndpointIdentity.h"

#include <powrprof.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#pragma comment(lib, "mmdevapi.lib")
#pragma comment(lib, "PowrProf.lib")

namespace ez::ownaudio {
namespace {
using namespace wasapi;
using namespace softmix;
using namespace std::chrono_literals;

class EndpointNotifications final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase,
    IMMNotificationClient> {
public:
    std::wstring source;
    std::function<void(DeviceEvent)> changed;
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override {
        if (flow == eRender && role == eMultimedia && (!id || source != id)) changed(DeviceEvent::defaultChanged);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR id) override {
        if (id && source == id) changed(DeviceEvent::outputRemoved);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id, DWORD state) override {
        if (state != DEVICE_STATE_ACTIVE) return OnDeviceRemoved(id);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

ULONG CALLBACK powerNotification(void* context, ULONG type, void*)
{
    const auto& changed = *static_cast<std::function<void(DeviceEvent)>*>(context);
    if (type == PBT_APMSUSPEND) changed(DeviceEvent::sleep);
    if (type == PBT_APMRESUMEAUTOMATIC || type == PBT_APMRESUMESUSPEND) changed(DeviceEvent::resume);
    return ERROR_SUCCESS;
}

bool supportedWindowsBuild()
{
    const auto ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return false;
    using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    const auto getVersion = reinterpret_cast<GetVersion>(GetProcAddress(ntdll, "RtlGetVersion"));
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    return getVersion && getVersion(&version) == 0 &&
           (version.dwMajorVersion > 10 || (version.dwMajorVersion == 10 && version.dwBuildNumber >= 20348));
}

enum class RenderPhase { starting, running, failed };
static_assert(std::atomic<RenderPhase>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);

class WindowsPlatform final : public Platform {
public:
    explicit WindowsPlatform(RelayDspGate& gate)
        : gate_(gate), mixer_(routeMixerConfig()) {
        for (auto& ceiling : renderCeilings_) std::atomic_init(&ceiling, 0.f);
    }

    ~WindowsPlatform() override {
        stopRender();
        if (power_) PowerUnregisterSuspendResumeNotification(power_);
        if (registered_) devices_->UnregisterEndpointNotificationCallback(notifications_.Get());
        if (dspStarted_) dsp_.stop();
    }

    bool readJournal(std::vector<Entry>& entries) override { return store_.readJournal(entries); }
    bool writeJournal(const std::vector<Entry>& entries) override { return store_.writeJournal(entries); }
    Reading readLevel(const Session& id) override { return store_.readLevel(id); }
    ReadStatus findSuccessor(const Session& id, Session& successor) override {
        return store_.findSuccessor(id, successor);
    }
    LevelWrite setLevel(const Session& id, Level expected, Level next, LevelCheck check) override {
        return store_.setLevel(id, expected, next, check);
    }

    void open(std::function<void(DeviceEvent)> changed) override {
        if (engine::otherProcessorRunning() || gate_.normalEngine())
            throw std::runtime_error("The FxSound route or another audio processor is active.");
        if (!supportedWindowsBuild())
            throw std::runtime_error("Process loopback requires Windows build 20348 or later.");
        dsp_.start(gate_, 0, false, true);
        dspStarted_ = true;
        if (dsp_.state() != RelayDspState::waiting)
            throw std::runtime_error("The DSP block is unavailable or already owned by another route.");
        devices_ = enumerator();
        auto device = defaultRender(devices_.Get());
        source_ = deviceId(device.Get());
        if (endpoint::driverForWindowsEndpoint(source_.c_str()) != endpoint::Driver::other)
            throw std::runtime_error("The default output is a virtual route or could not be verified.");
        notifications_ = Microsoft::WRL::Make<EndpointNotifications>();
        if (!notifications_) throw std::bad_alloc();
        notifications_->source = source_;
        notifications_->changed = changed;
        check(devices_->RegisterEndpointNotificationCallback(notifications_.Get()), "Register output notification");
        registered_ = true;
        powerChanged_ = std::move(changed);
        powerSubscription_ = {powerNotification, &powerChanged_};
        if (PowerRegisterSuspendResumeNotification(DEVICE_NOTIFY_CALLBACK,
                reinterpret_cast<HANDLE>(&powerSubscription_), &power_) != ERROR_SUCCESS)
            throw std::runtime_error("Could not register audio suspend and resume notifications.");
        const auto session = newGuid("Render session identifier");
        renderer_ = std::thread([this, session] { runRender(session); });
        const auto deadline = Clock::now() + 2s;
        while (renderPhase_.load(std::memory_order_acquire) == RenderPhase::starting && Clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        render();
    }

    Inventory inventory() override {
        auto current = store_.inventory(devices_.Get());
        if (current.source != source_) throw std::runtime_error("Default output changed.");
        return current;
    }

    WatchdogStart startWatchdog() override { return watchdog_.start(); }
    bool watchdogAlive() const override { return watchdog_.alive(); }
    void dismissWatchdog() noexcept override { watchdog_.dismiss(); }
    void retireWatchdog() noexcept override { watchdog_.retire(); }

    bool supportsCaptureRelease() const noexcept override { return true; }

    void releaseCapture(std::size_t slot) noexcept override {
        captures_[slot].reset();
        processes_[slot].reset();
        renderResets_.request(slot);
        const auto deadline = Clock::now() + 50ms;
        while (renderResets_.pending(slot) &&
               renderPhase_.load(std::memory_order_acquire) == RenderPhase::running && Clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        makeup_[slot] = {};
        renderCeilings_[slot].store(0.f, std::memory_order_release);
    }

    void startCapture(std::size_t slot, const Session& id) override {
        if (renderResets_.pending(slot)) throw std::runtime_error("The render slot is still releasing.");
        processes_[slot] = requireHandle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                        FALSE, id.pid), "Hold the captured process identity");
        if (processCreated(processes_[slot].get()) != id.created)
            throw std::runtime_error("An app process changed before capture.");
        captures_[slot] = std::make_unique<Capture>(id.pid, nullptr, true);
    }

    bool sessionInactive(const Session& id) override { return store_.sessionInactive(id); }

    CapturePacket pumpCapture(std::size_t slot) override {
        if (WaitForSingleObject(processes_[slot].get(), 0) != WAIT_TIMEOUT)
            throw std::runtime_error("A captured app process exited.");
        CapturePacket packet;
        captures_[slot]->drain([&](const BYTE* data, UINT32 frames, DWORD flags, UINT64,
                                   const WAVEFORMATEX& fmt) {
            packet.delivered = true;
            for (UINT32 offset = 0; offset < frames;) {
                const auto count = std::min<UINT32>(captureChunkFrames, frames - offset);
                for (UINT32 frame = 0; frame < count; ++frame) {
                    auto pair = sample(data, offset + frame, flags, fmt);
                    if (!makeup_[slot].apply(pair[0], pair[1]))
                        throw std::runtime_error("App capture exceeded its level before the volume trial.");
                    packet.audible = packet.audible || pair[0] != 0 || pair[1] != 0;
                    packet_[2 * frame] = pair[0];
                    packet_[2 * frame + 1] = pair[1];
                }
                if (!mixer_.push(static_cast<int>(slot), packet_.data(), static_cast<int>(count)))
                    throw std::runtime_error("App capture buffer overflowed.");
                offset += count;
            }
        });
        return packet;
    }

    bool primed(std::size_t slot) const override {
        return mixer_.stats(static_cast<int>(slot)).playing;
    }

    void setMakeup(std::size_t slot, float gain) override {
        if (gain != 1) {
            // The mixer already has unity-level audio from before the handoff.
            // Never multiply the pre-handoff packets still queued in WASAPI.
            captures_[slot]->drain([](const BYTE*, UINT32, DWORD, UINT64, const WAVEFORMATEX&) {});
        }
        makeup_[slot].arm(gain);
    }

    void fadeIn(std::size_t slot) override {
        renderCeilings_[slot].store(makeup_[slot].ceiling(), std::memory_order_release);
        mixer_.setGain(static_cast<int>(slot), Bus::personal, 1);
    }

    void fadeOut() override {
        for (int i = 0; i < maxApps; ++i) mixer_.setGain(i, Bus::personal, 0);
        fadeRequested_.store(true, std::memory_order_release);
        const auto deadline = Clock::now() + 50ms;
        while (!fadeComplete_.load(std::memory_order_acquire) &&
               renderPhase_.load(std::memory_order_acquire) == RenderPhase::running && Clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
    }

    void stopRender() noexcept override {
        renderStop_.store(true, std::memory_order_release);
        if (renderer_.joinable()) renderer_.join();
    }

    void render() override {
        if (renderPhase_.load(std::memory_order_acquire) != RenderPhase::running)
            throw std::runtime_error("The Windows render stream could not start or its output was lost.");
    }
    void publish(const Settings& settings) override { dsp_.publish(settings); }

private:
    void runRender(const GUID& session) noexcept {
        try {
            // WASAPI setup and teardown belong to the same thread as its audio client.
            Apartment apartment;
            const auto devices = enumerator();
            const auto device = getDevice(devices.Get(), source_);
            Render output(device.Get(), session, false);
            const auto target = renderTargetFrames(static_cast<int>(output.defaultPeriodFrames()));
            UINT32 frames = 0;
            check(output.tryFillBlock([](BYTE* data, UINT32 count) noexcept {
                std::memset(data, 0, count * 2 * sizeof(float));
                return true;
            }, target, frames), "prime render");
            output.start();
            renderPhase_.store(RenderPhase::running, std::memory_order_release);

            unsigned faded = 0;
            while (!renderStop_.load(std::memory_order_acquire)) {
                renderResets_.apply([this](std::size_t slot) noexcept {
                    mixer_.resetInput(static_cast<int>(slot));
                });
                const bool fading = fadeRequested_.load(std::memory_order_acquire);
                if (fading && faded >= gainRampFrames) {
                    UINT32 queued = 0;
                    if (FAILED(output.tryPadding(queued))) break;
                    if (!queued) fadeComplete_.store(true, std::memory_order_release);
                } else {
                    if (FAILED(output.tryFillBlock([this](BYTE* data, UINT32 count) noexcept {
                        return mixBlock(data, count);
                    }, target, frames))) break;
                    if (fading) faded += frames;
                }
                std::this_thread::sleep_for(1ms);
            }
        } catch (...) {
            // Report setup failures to the control thread.
        }
        if (!renderStop_.load(std::memory_order_acquire))
            renderPhase_.store(RenderPhase::failed, std::memory_order_release);
    }

    bool mixBlock(BYTE* data, UINT32 frames) noexcept {
        auto* samples = reinterpret_cast<float*>(data);
        if (!mixer_.process(samples, spare_.data(), static_cast<int>(frames)))
            return false;
        for (UINT32 i = 0; i < frames;) {
            const auto count = std::min<UINT32>(frames - i, WindowsRelayDsp::maxFrames);
            dsp_.process(0, samples + 2 * i, static_cast<int>(count));
            if (!ownRouteDspCanRender(dsp_.state()))
                return false;
            i += count;
        }
        float ceiling = 0;
        for (const auto& slot : renderCeilings_)
            ceiling += slot.load(std::memory_order_acquire);
        ceiling = std::min(ceiling, 1.f);
        for (UINT32 i = 0; i < 2 * frames; ++i)
            samples[i] = std::isfinite(samples[i]) ? std::clamp(samples[i], -ceiling, ceiling) : 0.f;
        return true;
    }

    Apartment apartment_;
    WindowsSessions store_;
    RelayDspGate& gate_;
    WindowsRelayDsp dsp_;
    bool dspStarted_ = false;
    SoftMixer mixer_;
    Watchdog watchdog_{L"--own-audio-watchdog"};
    ComPtr<IMMDeviceEnumerator> devices_;
    std::wstring source_;
    ComPtr<EndpointNotifications> notifications_;
    std::function<void(DeviceEvent)> powerChanged_;
    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS powerSubscription_{};
    HPOWERNOTIFY power_ = nullptr;
    bool registered_ = false;
    RenderResets renderResets_;
    std::atomic<RenderPhase> renderPhase_{RenderPhase::starting};
    std::atomic<bool> renderStop_{false}, fadeRequested_{false}, fadeComplete_{false};
    std::thread renderer_;
    std::array<Handle, maxApps> processes_;
    std::array<std::unique_ptr<Capture>, maxApps> captures_;
    std::array<CaptureMakeup, maxApps> makeup_{};
    std::array<std::atomic<float>, maxApps> renderCeilings_{};
    std::array<float, 2 * captureChunkFrames> packet_{};
    std::array<float, 2 * maxRenderQueueFrames> spare_{};
};
} // namespace

Route::Factory windowsPlatform(RelayDspGate& gate)
{
    return [&gate] { return std::make_unique<WindowsPlatform>(gate); };
}
} // namespace ez::ownaudio
