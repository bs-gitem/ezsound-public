// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "EZRelayDsp.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ez::ownaudio {

enum class Silence { none, sessionMute, sessionVolume };
inline constexpr bool ownAudioDefaultEnabled = false;
inline constexpr Silence trialSilencing = Silence::none;
inline constexpr float trialVolume = 0.001f;
inline constexpr int maxApps = 8;
inline constexpr auto stallLimit = std::chrono::milliseconds(200);

using Settings = RelayDspSettings;
using Clock = std::chrono::steady_clock;
using Process = std::uint32_t;

enum class Phase { off, starting, active, failed };
constexpr bool routeOwnsPower(Phase phase)
{
    return phase == Phase::starting || phase == Phase::active;
}
enum class DeviceEvent { unchanged, defaultChanged, outputRemoved, sleep, resume };
enum class WatchdogStart { ready, failed, jobRestricted };
enum class WatchdogEvent { parentExited, dismissed, retired, waitFailed };
int finishWatchdog(WatchdogEvent, const std::function<bool()>& restore);
struct State {
    Phase phase = Phase::off;
    std::string reason;
    int captured = 0;
    int skipped = 0;
    const char* admissionRule = "First eight eligible process trees by ascending root PID.";
    std::size_t waitingRestores = 0;
};
const char* phaseName(Phase phase);

template<class Recover>
void runStartupRecovery(bool liveLaunch, bool redirected, bool isolated, bool mixerCommand, Recover recover)
{
    if (liveLaunch && !redirected && !isolated && !mixerCommand) recover();
}

struct Session {
    Process pid = 0;
    std::uint64_t created = 0;
    std::wstring endpoint;
    std::wstring instance;
    std::wstring identifier;
    std::wstring ownerImage{};
    bool operator==(const Session& other) const;
};

bool provesSuccessorOwner(const Session& original, const Session& candidate);

struct Level {
    bool mute = false;
    float volume = 1;
    bool operator==(const Level& other) const;
};

enum class LevelCheck { both, changedProperty };
enum class LevelWrite { written, changed, failed };
bool matchesLevel(Level current, Level expected, Level next, LevelCheck check);

struct Entry {
    Session session;
    Level before;
    Level applied;
    std::int64_t waitingSince = 0;
};

struct ProcessLink {
    Process pid;
    Process parent;
};

struct Inventory {
    Process ownProcess = 0;
    std::wstring source;
    std::vector<ProcessLink> processes;
    std::vector<Session> active;
};

struct App {
    Process root;
    std::vector<Session> sessions;
    bool operator==(const App& other) const;
};
std::vector<App> selectApps(const Inventory&, int& skipped);

enum class ReadStatus { present, gone, unavailable };
struct Reading {
    ReadStatus status;
    Level level{};
};

class SessionStore {
public:
    virtual ~SessionStore() = default;
    // Keep the journal if the session is unavailable or has expired.
    virtual bool readJournal(std::vector<Entry>&) = 0;
    virtual bool writeJournal(const std::vector<Entry>&) = 0;
    virtual Reading readLevel(const Session&) = 0;
    virtual ReadStatus findSuccessor(const Session&, Session&) = 0;
    // Recheck the expected state immediately before changing a single property.
    virtual LevelWrite setLevel(const Session&, Level expected, Level next, LevelCheck) = 0;
};

struct Recovery {
    bool blocked = false;
    std::vector<Entry> waiting;
};
Recovery recoverJournal(SessionStore&, const std::vector<Entry>& active = {},
                        const std::vector<Entry>& known = {},
                        const std::vector<Session>& discarded = {});
bool restoreJournal(SessionStore&);
std::string encodeJournal(const std::vector<Entry>&);
bool decodeJournal(const std::string&, std::vector<Entry>&);

// All backend operations run on one thread. Only the notification callback
// supplied to open() can originate on another thread.
// One control producer and one render consumer. The producer stops pushing a
// slot before requesting reset and waits for acknowledgement before reusing it.
class RenderResets {
public:
    void request(std::size_t slot) noexcept {
        pending_.fetch_or(1u << slot, std::memory_order_release);
    }

    bool pending(std::size_t slot) const noexcept {
        return (pending_.load(std::memory_order_acquire) & (1u << slot)) != 0;
    }

    template<class Reset>
    void apply(Reset reset) noexcept {
        const auto requests = pending_.load(std::memory_order_acquire);
        for (std::size_t slot = 0; slot < maxApps; ++slot)
            if (requests & (1u << slot)) reset(slot);
        if (requests) pending_.fetch_and(~requests, std::memory_order_release);
    }

private:
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    std::atomic<unsigned> pending_{0};
};

// Bound the volume trial by the peak observed before attenuation.
class CaptureMakeup {
public:
    void arm(float gain) noexcept { gain_ = gain; }
    float ceiling() const noexcept { return gain_ != 1.f ? peak_ : 1.f; }

    bool apply(float& left, float& right) noexcept {
        if (!std::isfinite(left)) left = 0;
        if (!std::isfinite(right)) right = 0;
        const auto inputPeak = std::max(std::abs(left), std::abs(right));
        if (gain_ == 1.f) {
            peak_ = std::max(peak_, std::min(inputPeak, 1.f));
            return true;
        }
        const bool safe = inputPeak * gain_ <= peak_;
        if (!safe) gain_ = 0;
        left = std::clamp(left * gain_, -peak_, peak_);
        right = std::clamp(right * gain_, -peak_, peak_);
        return safe;
    }

private:
    float gain_ = 1.f;
    float peak_ = 0;
};

struct CapturePacket {
    bool delivered = false;
    bool audible = false;
};

class Platform : public SessionStore {
public:
    virtual void open(std::function<void(DeviceEvent)> deviceChanged) = 0;
    virtual Inventory inventory() = 0;
    virtual WatchdogStart startWatchdog() = 0;
    virtual bool watchdogAlive() const = 0;
    virtual void dismissWatchdog() noexcept = 0;
    // End protection after route cleanup, leaving the pending journal for retry.
    virtual void retireWatchdog() noexcept = 0;
    virtual void startCapture(std::size_t slot, const Session&) = 0;
    virtual bool supportsCaptureRelease() const noexcept { return false; }
    virtual void releaseCapture(std::size_t) noexcept {}
    // Packet delivery indicates liveness. Audible samples qualify the handoff.
    virtual CapturePacket pumpCapture(std::size_t slot) = 0;
    virtual bool sessionInactive(const Session&) = 0;
    virtual bool primed(std::size_t slot) const = 0;
    virtual void setMakeup(std::size_t slot, float gain) = 0;
    virtual void fadeIn(std::size_t slot) = 0;
    virtual void fadeOut() = 0;
    virtual void stopRender() noexcept = 0;
    virtual void render() = 0;
    virtual void publish(const Settings&) = 0;
};

class Route {
public:
    using Factory = std::function<std::unique_ptr<Platform>()>;
    Route(Silence mode, const Factory& factory, std::size_t waitingRestores = 0);
    ~Route();
    void start(const Settings&, bool requested = true, bool processorActive = false);
    void stop();
    void retryWaitingRestores();
    void publish(const Settings&);
    State state() const;
    void deviceChanged(DeviceEvent);

private:
    void run();
    void setState(State);
    const Silence mode_;
    const Factory factory_;
    std::mutex lifecycle_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    std::future<void> recoveryWorker_;
    State state_;
    Settings settings_;
    bool published_ = false;
    bool stop_ = false;
    DeviceEvent deviceEvent_ = DeviceEvent::unchanged;
};

} // namespace ez::ownaudio
