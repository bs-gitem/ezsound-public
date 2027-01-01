// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "SessionChannelVolume.h"
#include "SessionJournalFile.h"
#include "../AppRouter.h"
#include <audioclient.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include "ChannelPeaks.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

namespace ezmix {

struct ActiveApp {
    juce::String path;
    float peak{};
};
using ActiveApps = std::map<juce::String, ActiveApp>;

inline void addActiveApp(ActiveApps& apps, const juce::String& exe, const juce::String& path, float peak) {
    if (exe.isEmpty() || ez::apps::isEngineExe(exe) || exe == "ez-hardware-sidecar.exe") return;
    auto& app = apps[exe];
    if (app.path.isEmpty()) app.path = path;
    if (validSessionScalar(peak)) app.peak = (std::max)(app.peak, peak);
}

// The state of the worker. The worker thread shares ownership of it, so a stalled
// Core Audio call can outlive the owner safely.
class SessionWorker {
public:
    // An empty path keeps no journal.
    explicit SessionWorker(std::wstring journal = {}) : journalPath(std::move(journal)) { publish({}); }

    static bool runShared(std::shared_ptr<SessionWorker> self) {
        self->run(); // Its COM objects are gone when it returns.
        return self->restored;
    }

    void requestStop() {
        {
            std::lock_guard<std::mutex> lock(control);
            stopping = true;
            edits = {};
        }
        wake.notify_one();
    }

    void setAssignments(SessionAssignments rules) {
        std::lock_guard<std::mutex> lock(control);
        if (rules == assignments) return;
        assignments = std::move(rules);
        assignmentsChanged = true;
    }

    void setChannel(std::string_view id, const SessionVolumeValues& values) {
        const auto channel = sessionChannelIndex(id);
        if (!channel) return;
        std::lock_guard<std::mutex> lock(control);
        auto& next = edits[*channel];
        if (values.gain && validSessionScalar(*values.gain)) next.gain = values.gain;
        if (values.mute) next.mute = values.mute;
    }

    unsigned adoptedMutes() const noexcept { return adopted.load(std::memory_order_relaxed); }

    // True once after the worker gave up on a level or mute that Windows refused.
    bool takeWriteFailure() noexcept { return writeFailed.exchange(false); }
    bool recoverySaveBlocked() const noexcept { return recoveryBlocked.load(std::memory_order_relaxed); }

    SessionChannelLevels levels() const noexcept {
        SessionChannelLevels result{};
        for (std::size_t i = 0; i < result.size(); ++i) {
            const auto left = published[i].load(std::memory_order_relaxed);
            result[i].hasApp = left != noApp;
            if (left >= 0.f) result[i].peak = StereoPeak{left, publishedRight[i].load(std::memory_order_relaxed)};
        }
        return result;
    }

    std::shared_ptr<const ActiveApps> activeApps() const { return std::atomic_load(&publishedApps); }

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;

    struct Apartment {
        const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    };

    // The notification keeps a reference to each new control until the MTA worker
    // drains it. The enumerator alone can miss a session delivered by this callback.
    class SessionCreated final : public IAudioSessionNotification {
    public:
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
            if (!result) return E_POINTER;
            *result = nullptr;
            if (iid != __uuidof(IUnknown) && iid != __uuidof(IAudioSessionNotification)) return E_NOINTERFACE;
            *result = static_cast<IAudioSessionNotification*>(this);
            AddRef();
            return S_OK;
        }

        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
        ULONG STDMETHODCALLTYPE Release() override {
            const auto count = --refs;
            if (!count) delete this;
            return count;
        }

        HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl* session) override {
            if (!session) return E_POINTER;
            try {
                std::lock_guard<std::mutex> lock(queueMutex);
                if (collecting) {
                    queue.emplace_back(session);
                    ready.store(true, std::memory_order_release);
                }
            } catch (...) {
                return E_OUTOFMEMORY; // The periodic scan remains available.
            }
            return S_OK;
        }

        bool pending() const noexcept { return ready.load(std::memory_order_acquire); }

        std::vector<Ptr<IAudioSessionControl>> take(bool keepCollecting = true) {
            std::vector<Ptr<IAudioSessionControl>> received;
            std::lock_guard<std::mutex> lock(queueMutex);
            collecting = keepCollecting;
            received.swap(queue);
            ready.store(false, std::memory_order_release);
            return received;
        }

    private:
        std::atomic<ULONG> refs{1};
        std::atomic<bool> ready{false};
        std::mutex queueMutex;
        std::vector<Ptr<IAudioSessionControl>> queue;
        bool collecting{true};
    };

    // Device and default changes only raise a flag. The worker enumerates and writes.
    class OutputsChanged final : public IMMNotificationClient {
    public:
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
            if (!result) return E_POINTER;
            *result = nullptr;
            if (iid != __uuidof(IUnknown) && iid != __uuidof(IMMNotificationClient)) return E_NOINTERFACE;
            *result = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }

        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
        ULONG STDMETHODCALLTYPE Release() override {
            const auto count = --refs;
            if (!count) delete this;
            return count;
        }

        HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return flag(); }
        HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return flag(); }
        HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return flag(); }
        HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return flag(); }
        HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

        bool take() noexcept { return changed.exchange(false); }

    private:
        HRESULT flag() noexcept { changed.store(true); return S_OK; }
        std::atomic<ULONG> refs{1};
        std::atomic<bool> changed{false};
    };

    struct Endpoint {
        Ptr<IAudioSessionManager2> manager;
        Ptr<SessionCreated> events;

        ~Endpoint() {
            if (events) {
                events->take(false);
                manager->UnregisterSessionNotification(events.Get());
            }
        }

        bool sessions(IMMDevice& device, Ptr<IAudioSessionEnumerator>& list, int& count) {
            if (!manager && FAILED(device.Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                                    reinterpret_cast<void**>(manager.GetAddressOf())))) return false;
            if (FAILED(manager->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&count))) return false;
            if (!events) {
                Ptr<SessionCreated> sink;
                sink.Attach(new SessionCreated);
                if (SUCCEEDED(manager->RegisterSessionNotification(sink.Get()))) {
                    events = std::move(sink);
                    // Include sessions created between the initial snapshot and registration.
                    Ptr<IAudioSessionEnumerator> fresh;
                    int freshCount{};
                    if (SUCCEEDED(manager->GetSessionEnumerator(&fresh)) && SUCCEEDED(fresh->GetCount(&freshCount))) {
                        list = std::move(fresh);
                        count = freshCount;
                    }
                }
            }
            return true;
        }
    };

    class CoreAudio final : public SessionVolumeAdapter {
    public:
        ~CoreAudio() { unwatchOutputs(); }

        bool takeOutputChange() noexcept { return outputEvents && outputEvents->take(); }

        bool hasNewSessions() const {
            for (const auto& entry : endpoints)
                if (entry.second.events && entry.second.events->pending()) return true;
            return false;
        }

        void pollOutputs() {
            activeOutputs.clear();
            Ptr<IMMDeviceCollection> outputs;
            UINT count{};
            if (!devices) CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices));
            if (devices && SUCCEEDED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs)) &&
                SUCCEEDED(outputs->GetCount(&count))) {
                for (UINT i = 0; i < count; ++i) {
                    Ptr<IMMDevice> device;
                    LPWSTR rawId{};
                    if (FAILED(outputs->Item(i, &device)) || FAILED(device->GetId(&rawId)) || !rawId) continue;
                    const auto id = takeId(rawId);
                    activeOutputs.insert(id);
                    scanEndpoint(id, *device.Get());
                }
                for (auto endpoint = endpoints.begin(); endpoint != endpoints.end();) {
                    if (activeOutputs.count(endpoint->first)) ++endpoint;
                    else endpoint = endpoints.erase(endpoint);
                }
                watchOutputs(); // Without it the periodic poll still finds changes.
            } else {
                endpoints.clear();
                unwatchOutputs();
                devices.Reset();
            }
        }

        std::vector<VolumeSession> scan() override {
            for (auto& [id, endpoint] : endpoints) {
                if (!endpoint.events || !endpoint.events->pending()) continue;
                for (const auto& session : endpoint.events->take()) remember(id, *session.Get());
            }
            std::vector<VolumeSession> result;
            for (auto session = sessions.begin(); session != sessions.end();) {
                auto& item = session->second;
                AudioSessionState state{};
                const auto status = item.control->GetState(&state);
                // A removed device is not an ended session. Keep it so a pending restore stays pending.
                item.lost = status == AUDCLNT_E_DEVICE_INVALIDATED;
                if (gone(status, state) || (item.lost && item.ownerExited())) {
                    session = sessions.erase(session);
                    continue;
                }
                item.info.onActiveOutput = SUCCEEDED(status) && activeOutputs.count(session->first.output) != 0;
                if (item.info.onActiveOutput && !item.info.systemSounds && item.info.exe.empty()) item.resolveOwner();
                result.push_back(item.info);
                ++session;
            }
            return result;
        }

        SessionVolumeValues read(const SessionVolumeKey& key) override {
            const auto& item = sessions.at(key);
            return item.volume ? read(*item.volume.Get()) : SessionVolumeValues{};
        }

        bool ended(std::uint32_t pid, std::uint64_t created) override {
            return !pid || ez::apps::routingProcessExpired(pid, created);
        }

        void applyBatch(std::vector<SessionVolumeEdit>& edits, const std::function<bool()>& writeAhead) override {
            // Read both fields before the first write of the batch.
            for (auto& edit : edits) {
                auto& session = sessions.at(edit.key);
                if (session.volume) edit.before = read(*session.volume.Get());
            }
            if (!writeAhead()) return;
            for (auto& edit : edits) {
                auto& session = sessions.at(edit.key);
                AudioSessionState state{};
                const auto status = session.control->GetState(&state);
                if (status == AUDCLNT_E_DEVICE_INVALIDATED) session.lost = true; // Stays at retry below.
                const bool restoring = !edit.reapply && (edit.expected.gain || edit.expected.mute);
                if (gone(status, state) || ((session.lost || restoring) && session.ownerExited())) {
                    edit.gainResult = edit.muteResult = SessionWrite::ended;
                    continue;
                }
                if (FAILED(status) || !session.volume) continue;
                const auto owner = session.owner();
                if (!restoring && (!session.info.onActiveOutput || owner != Owner::same ||
                                   !edit.before.gain || !edit.before.mute)) continue;
                if (owner == Owner::unknown) continue; // The query failed: keep the restore pending.
                if (restoring && owner == Owner::changed) {
                    edit.gainResult = edit.muteResult = SessionWrite::changedOutside;
                    continue;
                }
                auto& volume = *session.volume.Get();
                // A live retry may write only from the snapshot used for the journal.
                if (edit.target.gain) {
                    const auto current = edit.expected.gain && (restoring || edit.expected.gain == edit.before.gain)
                        ? readGain(volume) : edit.before.gain;
                    edit.gainResult = writeField(edit.target.gain, edit.expected.gain, current, restoring,
                                                 [&](float value) { return volume.SetMasterVolume(value, nullptr); });
                }
                if (edit.target.mute) {
                    const auto current = edit.expected.mute && (restoring || edit.expected.mute == edit.before.mute)
                        ? readMute(volume) : edit.before.mute;
                    edit.muteResult = writeField(edit.target.mute, edit.expected.mute, current, restoring,
                                                 [&](bool value) { return volume.SetMute(value ? TRUE : FALSE, nullptr); });
                }
            }
        }

        ActiveApps sampleApps() {
            ActiveApps result;
            for (auto& [key, item] : sessions) {
                item.sample.reset();
                if (!item.info.onActiveOutput || item.owner() != Owner::same) continue;
                AudioSessionState state{};
                if (FAILED(item.control->GetState(&state)) || state == AudioSessionStateExpired) continue;
                if (state == AudioSessionStateInactive) {
                    item.sample = StereoPeak{};
                    continue;
                }
                if (item.meter) {
                    item.sample = readStereoPeak(*item.meter.Get());
                    // A session can report its aggregate peak even when its channel reads fail or return zero channels.
                    const bool usable = item.sample && validSessionScalar(item.sample->left) &&
                        validSessionScalar(item.sample->right);
                    if (!usable) item.sample.reset();
                    if (!item.sample || (item.sample->left == 0.f && item.sample->right == 0.f)) {
                        float peak{};
                        if (SUCCEEDED(item.meter->GetPeakValue(&peak)) && validSessionScalar(peak))
                            item.sample = StereoPeak{peak, peak};
                    }
                }
                if (!item.info.systemSounds)
                    addActiveApp(result, juce::String(item.info.exe), item.path,
                                 item.sample ? (std::max)(item.sample->left, item.sample->right) : 0.f);
            }
            return result;
        }

        std::optional<StereoPeak> peak(const SessionVolumeKey& key) override {
            return sessions.at(key).sample;
        }

    private:
        enum class Owner { same, changed, unknown };

        struct CachedSession {
            VolumeSession info;
            Ptr<IAudioSessionControl2> control;
            Ptr<ISimpleAudioVolume> volume;
            Ptr<IAudioMeterInformation> meter;
            ez::apps::ProcessHandle process{nullptr, CloseHandle};
            juce::String path;
            std::optional<StereoPeak> sample;
            DWORD ownerPid{};
            bool lost{}; // The output went away. remember() takes new interfaces for the same key.

            bool ownerExited() const { return process && WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0; }

            void resolveOwner() {
                DWORD pid{};
                const auto status = control->GetProcessId(&pid);
                if (status == S_OK && pid == GetCurrentProcessId()) return; // Never this program, whatever its name.
                if (control->IsSystemSoundsSession() == S_OK || (status == S_OK && pid == 0)) {
                    info.systemSounds = true;
                } else if (status == S_OK) {
                    auto candidate = ez::apps::openRoutingProcess(pid);
                    const auto identity = ez::apps::identityOf(candidate.get());
                    if (!identity.instance || identity.exe.isEmpty() || ez::apps::isEngineExe(identity.exe)) return;
                    info.exe = identity.exe.toStdString();
                    path = identity.path;
                    ownerPid = pid;
                    process = std::move(candidate);
                    info.pid = pid;
                    info.created = identity.instance;
                }
            }

            Owner owner() const {
                if (info.systemSounds) return Owner::same;
                if (!process) return Owner::changed;
                const auto running = WaitForSingleObject(process.get(), 0);
                if (running == WAIT_OBJECT_0) return Owner::changed;
                DWORD pid{};
                const auto status = control->GetProcessId(&pid);
                if (running != WAIT_TIMEOUT || FAILED(status)) return Owner::unknown;
                return status == S_OK && pid == ownerPid ? Owner::same : Owner::changed;
            }
        };

        void watchOutputs() {
            if (outputEvents) return;
            Ptr<OutputsChanged> sink;
            sink.Attach(new OutputsChanged);
            if (SUCCEEDED(devices->RegisterEndpointNotificationCallback(sink.Get()))) outputEvents = std::move(sink);
        }

        void unwatchOutputs() noexcept {
            if (outputEvents) devices->UnregisterEndpointNotificationCallback(outputEvents.Get());
            outputEvents.Reset();
        }

        static std::wstring takeId(LPWSTR raw) {
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(raw, CoTaskMemFree);
            return owned.get();
        }

        static bool gone(HRESULT status, AudioSessionState state) {
            return SUCCEEDED(status) && state == AudioSessionStateExpired;
        }

        void scanEndpoint(const std::wstring& id, IMMDevice& device) {
            auto& endpoint = endpoints[id];
            Ptr<IAudioSessionEnumerator> list;
            int count{};
            if (!endpoint.sessions(device, list, count)) {
                endpoints.erase(id); // Reacquire the manager at the next poll.
                return;
            }
            for (int i = 0; i < count; ++i) {
                Ptr<IAudioSessionControl> session;
                if (SUCCEEDED(list->GetSession(i, &session))) remember(id, *session.Get());
            }
        }

        void remember(const std::wstring& output, IAudioSessionControl& base) {
            Ptr<IAudioSessionControl> session(&base);
            Ptr<IAudioSessionControl2> control;
            LPWSTR rawId{};
            if (FAILED(session.As(&control)) || FAILED(control->GetSessionInstanceIdentifier(&rawId)) || !rawId) return;
            const SessionVolumeKey key{output, takeId(rawId)};
            if (key.instance.empty()) return;
            auto [entry, added] = sessions.try_emplace(key);
            auto& item = entry->second;
            if (!added && !item.lost) return;
            item.lost = false;
            item.info.key = key;
            item.control = std::move(control);
            LPWSTR persistent{};
            if (SUCCEEDED(item.control->GetSessionIdentifier(&persistent)) && persistent)
                item.info.persistent = takeId(persistent);
            session.As(&item.volume);
            session.As(&item.meter);
        }

        static std::optional<float> readGain(ISimpleAudioVolume& volume) {
            float value{};
            if (SUCCEEDED(volume.GetMasterVolume(&value)) && validSessionScalar(value)) return value;
            return {};
        }

        static std::optional<bool> readMute(ISimpleAudioVolume& volume) {
            BOOL value{};
            if (SUCCEEDED(volume.GetMute(&value))) return value != FALSE;
            return {};
        }

        static SessionVolumeValues read(ISimpleAudioVolume& volume) { return {readGain(volume), readMute(volume)}; }

        template <class T, class Setter>
        static SessionWrite writeField(std::optional<T> target, std::optional<T> expected,
                                       std::optional<T> current, bool restoring, Setter setter) {
            if (!current) return SessionWrite::retry;
            if (expected && current != expected) return SessionWrite::changedOutside;
            if (current == target) return SessionWrite::unchanged;
            if (SUCCEEDED(setter(*target))) return SessionWrite::written;
            return restoring ? SessionWrite::retry : SessionWrite::failed;
        }

        Ptr<IMMDeviceEnumerator> devices;
        Ptr<OutputsChanged> outputEvents;
        std::set<std::wstring> activeOutputs;
        std::map<SessionVolumeKey, CachedSession> sessions;
        std::map<std::wstring, Endpoint> endpoints;
    };

    // The left atomic also carries the two no-value cases.
    static constexpr float noApp = -1.f, unreadable = -2.f;
    void publish(const SessionChannelLevels& levels) noexcept {
        for (std::size_t i = 0; i < levels.size(); ++i) {
            const auto& level = levels[i];
            publishedRight[i].store(level.peak ? level.peak->right : 0.f, std::memory_order_relaxed);
            published[i].store(level.peak ? level.peak->left : level.hasApp ? unreadable : noApp,
                               std::memory_order_relaxed);
        }
    }

    void run() {
        using Clock = std::chrono::steady_clock;
        Apartment apartment;
        if (FAILED(apartment.result)) return;
        CoreAudio adapter;
        std::optional<SessionJournalFile> journal;
        if (!journalPath.empty()) journal.emplace(journalPath);
        SessionChannelVolume channels(adapter, journal ? &*journal : nullptr);
        auto frame = Clock::now();
        auto nextScan = frame;
        unsigned reportedFailures{};
        bool first = true;
        for (;;) {
            std::optional<SessionAssignments> rules;
            decltype(edits) queued{};
            {
                std::unique_lock<std::mutex> lock(control);
                if (wake.wait_until(lock, frame, [this] { return stopping; })) break;
                if (first || assignmentsChanged) rules = assignments;
                assignmentsChanged = false;
                queued.swap(edits);
            }
            first = false;
            bool changed = rules.has_value();
            if (rules) channels.setAssignments(std::move(*rules));
            for (std::size_t i = 0; i < queued.size(); ++i) {
                if (!queued[i].gain && !queued[i].mute) continue;
                channels.setChannel(sessionChannelIds[i], queued[i]);
                changed = true;
            }

            const auto now = Clock::now();
            const bool poll = now >= nextScan;
            if (poll) {
                adapter.pollOutputs();
                nextScan = now + std::chrono::seconds(2);
            }
            if (poll || adapter.hasNewSessions()) {
                channels.rescan();
            } else if (changed) {
                channels.flush();
            }
            if (channels.abandonedWrites() != reportedFailures) {
                reportedFailures = channels.abandonedWrites();
                writeFailed.store(true);
            }
            recoveryBlocked.store(channels.recoverySaveBlocked(), std::memory_order_relaxed);
            auto apps = std::make_shared<const ActiveApps>(adapter.sampleApps());
            std::atomic_store(&publishedApps, std::move(apps));
            publish(channels.levels());
            adopted.store(channels.adoptedMutes(), std::memory_order_relaxed);
            if (adapter.takeOutputChange()) nextScan = Clock::now(); // Enumerate on the next frame.
            frame = Clock::now() + std::chrono::milliseconds(33);
        }
        restored = channels.close();
        // A transient COM failure can leave a field pending. Retry only restore,
        // so shutdown never sends queued channel values or resumes discovery.
        for (int attempt = 0; !restored && attempt < 2; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
            adapter.pollOutputs(); // Rebinds a returned device. It writes nothing.
            restored = channels.close();
        }
        publish({});
        std::atomic_store(&publishedApps, std::make_shared<const ActiveApps>());
        // The policy, subscriptions, controls and device enumerator die before CoUninitialize.
    }

    std::shared_ptr<const ActiveApps> publishedApps = std::make_shared<const ActiveApps>();
    const std::wstring journalPath;
    std::atomic<unsigned> adopted{};
    std::mutex control;
    std::condition_variable wake;
    SessionAssignments assignments;
    std::array<SessionVolumeValues, sessionChannelIds.size()> edits{};
    std::array<std::atomic<float>, sessionChannelIds.size()> published, publishedRight;
    std::atomic<bool> writeFailed{false};
    std::atomic<bool> recoveryBlocked{false};
    bool assignmentsChanged{}, stopping{}, restored{true};
};

// Start, stop and queue edits on the message thread. The dedicated MTA owns all
// Core Audio I/O. The UI reads published peaks without a COM call or a lock.
class WindowsSessionVolume {
public:
    static constexpr std::chrono::seconds closeLimit{5};

    explicit WindowsSessionVolume(std::wstring journal = {})
        : state(std::make_shared<SessionWorker>(std::move(journal))) {}
    ~WindowsSessionVolume() { stop(); }

    void start() {
        if (worker.joinable() || closed.valid()) return;
        std::packaged_task<bool(std::shared_ptr<SessionWorker>)> task(&SessionWorker::runShared);
        closed = task.get_future();
        worker = std::thread(std::move(task), state);
    }

    // Bounded. False when a session was not restored, also when an audio call did not answer.
    bool stop(std::chrono::milliseconds limit = closeLimit) {
        state->requestStop();
        if (!worker.joinable()) return restored;
        if (closed.wait_for(limit) != std::future_status::ready) {
            worker.detach(); // It keeps its own state and restores if the call answers in time.
            return restored = false;
        }
        worker.join();
        return restored = closed.get();
    }

    void setAssignments(SessionAssignments rules) { state->setAssignments(std::move(rules)); }
    void setChannel(std::string_view id, const SessionVolumeValues& values) { state->setChannel(id, values); }
    bool takeWriteFailure() noexcept { return state->takeWriteFailure(); }
    bool recoverySaveBlocked() const noexcept { return state->recoverySaveBlocked(); }
    unsigned adoptedMutes() const noexcept { return state->adoptedMutes(); }
    SessionChannelLevels levels() const noexcept { return state->levels(); }
    std::shared_ptr<const ActiveApps> activeApps() const { return state->activeApps(); }

private:
    const std::shared_ptr<SessionWorker> state;
    std::future<bool> closed;
    std::thread worker;
    bool restored{true};
};

} // namespace ezmix
