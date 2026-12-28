// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Route.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace ez::ownaudio {
namespace {
using namespace std::chrono_literals;

constexpr auto waitingRestoreLimit = 30s;

std::int64_t wallClockSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

bool pastAutomaticMuteRestoreWindow(const Entry& entry, std::int64_t now)
{
    return entry.waitingSince > 0 &&
           (entry.waitingSince > now || now - entry.waitingSince >= waitingRestoreLimit.count());
}

bool under(Process pid, Process root, const std::vector<ProcessLink>& links)
{
    for (std::size_t i = 0; pid && i <= links.size(); ++i) {
        if (pid == root) return true;
        const auto link = std::find_if(links.begin(), links.end(),
            [pid](const auto& candidate) { return candidate.pid == pid; });
        if (link == links.end()) break;
        pid = link->parent;
    }
    return false;
}

Level silenced(Level old, Silence mode)
{
    if (mode == Silence::sessionMute) old.mute = true;
    if (mode == Silence::sessionVolume) old.volume = trialVolume;
    return old;
}

bool sameTrialVolume(float current, float expected)
{
    constexpr float readbackTolerance = 0.0000001f;
    return std::abs(current - expected) <= readbackTolerance;
}

struct Capture {
    std::optional<App> app;
    Clock::time_point lastSample;
    bool seenSamples = false;
    bool routed = false;
    float makeup = 1;
    std::vector<Session> held{};
};

const Session& rootSession(const App& app)
{
    return *std::find_if(app.sessions.begin(), app.sessions.end(), [&](const Session& session) {
        return session.pid == app.root;
    });
}

bool sameCaptureRoot(const App& current, const App& selected)
{
    return current.root == selected.root && rootSession(current).created == rootSession(selected).created;
}

const char* deviceReason(DeviceEvent event)
{
    switch (event) {
        case DeviceEvent::defaultChanged: return "Default output changed.";
        case DeviceEvent::outputRemoved: return "The output was removed or disabled.";
        case DeviceEvent::sleep: return "Windows suspended the audio route.";
        case DeviceEvent::resume: return "Windows resumed from sleep.";
        case DeviceEvent::unchanged: return nullptr;
    }
    return nullptr;
}

void require(bool condition, const char* reason)
{
    if (!condition) throw std::runtime_error(reason);
}
} // namespace

int finishWatchdog(WatchdogEvent event, const std::function<bool()>& restore)
{
    if (event == WatchdogEvent::dismissed) return 0;
    if (event == WatchdogEvent::retired) return 4;
    if (event != WatchdogEvent::parentExited) return 2;
    return restore() ? 0 : 3;
}

const char* phaseName(Phase phase)
{
    switch (phase) {
        case Phase::off: return "off";
        case Phase::starting: return "starting";
        case Phase::active: return "active";
        case Phase::failed: return "failed";
    }
    return "failed";
}

bool Session::operator==(const Session& other) const
{
    return std::tie(pid, created, endpoint, instance) ==
           std::tie(other.pid, other.created, other.endpoint, other.instance);
}

bool provesSuccessorOwner(const Session& original, const Session& candidate)
{
    if (!candidate.pid || !candidate.created || candidate.instance.empty() ||
        original.endpoint != candidate.endpoint || original.identifier.empty() ||
        original.identifier != candidate.identifier) return false;
    return (original.pid == candidate.pid && original.created == candidate.created) ||
           (!original.ownerImage.empty() && original.ownerImage == candidate.ownerImage);
}

bool Level::operator==(const Level& other) const
{
    return mute == other.mute && volume == other.volume;
}

bool matchesLevel(Level current, Level expected, Level next, LevelCheck check)
{
    if (check == LevelCheck::both) return current == expected;
    if (expected.mute != next.mute && expected.volume == next.volume)
        return current.mute == expected.mute;
    if (expected.mute == next.mute && expected.volume != next.volume)
        return sameTrialVolume(current.volume, expected.volume);
    return false;
}

bool App::operator==(const App& other) const
{
    return root == other.root && sessions == other.sessions;
}

std::vector<App> selectApps(const Inventory& inventory, int& skipped)
{
    auto sessions = inventory.active;
    std::sort(sessions.begin(), sessions.end(), [](const Session& a, const Session& b) {
        return std::tie(a.pid, a.endpoint, a.instance) < std::tie(b.pid, b.endpoint, b.instance);
    });
    std::vector<App> result;
    skipped = 0;
    Process previousRoot = 0;
    for (const auto& session : sessions) {
        const auto pid = session.pid;
        if (!pid || session.endpoint != inventory.source ||
            std::none_of(inventory.processes.begin(), inventory.processes.end(),
                        [pid](const auto& link) { return link.pid == pid; }) ||
            under(pid, inventory.ownProcess, inventory.processes) ||
            under(inventory.ownProcess, pid, inventory.processes))
            continue;
        const auto contains = [&](const Session& other) {
            return under(other.pid, pid, inventory.processes);
        };
        // Process capture spans endpoints. Refuse trees with an audible session
        // elsewhere and avoid overlapping captures by choosing the top session PID.
        if (std::any_of(sessions.begin(), sessions.end(), [&](const Session& other) {
            return (contains(other) && (other.endpoint != inventory.source || !other.created || other.instance.empty())) ||
                   (other.pid != pid && other.endpoint == inventory.source &&
                    !under(inventory.ownProcess, other.pid, inventory.processes) &&
                    under(pid, other.pid, inventory.processes));
        })) continue;
        if (previousRoot == pid) continue;
        previousRoot = pid;
        if (result.size() == maxApps) {
            ++skipped;
            continue;
        }
        App app{pid, {}};
        std::copy_if(sessions.begin(), sessions.end(), std::back_inserter(app.sessions), contains);
        result.push_back(std::move(app));
    }
    return result;
}

Recovery recoverJournal(SessionStore& store, const std::vector<Entry>& active,
                        const std::vector<Entry>& known, const std::vector<Session>& discarded)
{
    std::vector<Entry> journal;
    const bool readable = store.readJournal(journal);
    if (!readable) {
        if (known.empty() && active.empty()) return {true, {}};
        journal.clear();
    }
    bool repairJournal = !readable;
    const auto remember = [&](const Entry& entry) {
        const auto found = std::find_if(journal.begin(), journal.end(), [&](const Entry& saved) {
            return saved.session == entry.session;
        });
        if (found == journal.end()) {
            journal.push_back(entry);
            repairJournal = true;
        } else {
            const auto storedWait = found->waitingSince;
            *found = entry;
            if (storedWait && (!entry.waitingSince || storedWait < entry.waitingSince))
                found->waitingSince = storedWait;
            repairJournal |= found->waitingSince != storedWait;
        }
    };
    for (const auto& entry : known) remember(entry);
    for (const auto& entry : active) remember(entry);

    Recovery result;
    std::vector<Entry> pending;
    const auto now = wallClockSeconds();
    for (auto& entry : journal) {
        if (std::find(discarded.begin(), discarded.end(), entry.session) != discarded.end()) continue;
        if (std::any_of(active.begin(), active.end(), [&](const auto& live) {
                return entry.session == live.session;
            })) {
            pending.push_back(entry);
            continue;
        }
        auto target = entry.session;
        auto current = store.readLevel(target);
        const bool originalGone = current.status == ReadStatus::gone;
        if (originalGone && !target.identifier.empty()) {
            Session successor;
            current.status = store.findSuccessor(target, successor);
            if (current.status == ReadStatus::present) {
                if (provesSuccessorOwner(target, successor)) {
                    target = std::move(successor);
                    current = store.readLevel(target);
                } else {
                    current.status = ReadStatus::unavailable;
                }
            }
        }
        const bool unavailable = current.status == ReadStatus::unavailable;
        const bool pastWindow = pastAutomaticMuteRestoreWindow(entry, now);
        const bool stillSilenced = current.status == ReadStatus::present &&
            matchesLevel(current.level, entry.applied, entry.before, LevelCheck::changedProperty);
        const bool deferMute = stillSilenced && pastWindow && entry.applied.mute != entry.before.mute;
        const bool writeFailed = stillSilenced && !deferMute &&
            store.setLevel(target, entry.applied, entry.before, LevelCheck::changedProperty) == LevelWrite::failed;
        if (current.status != ReadStatus::present || writeFailed || deferMute) {
            if (!entry.waitingSince) {
                entry.waitingSince = now;
                // A pre-identifier journal stays untouched on the first lookup.
                repairJournal |= !entry.session.identifier.empty();
            }
            result.waiting.push_back(entry);
            pending.push_back(entry);
            result.blocked |= !pastWindow && ((unavailable && !originalGone) || writeFailed);
        }
    }
    // The saved entries stay authoritative until their replacement reaches disk.
    if ((repairJournal || pending.size() != journal.size()) && !store.writeJournal(pending))
        result.blocked = true;
    return result;
}

bool restoreJournal(SessionStore& store)
{
    const auto recovery = recoverJournal(store);
    return !recovery.blocked && recovery.waiting.empty();
}

Route::Route(Silence mode, const Factory& factory, std::size_t waitingRestores)
    : mode_(mode), factory_(factory)
{
    state_.waitingRestores = waitingRestores;
}
Route::~Route() { stop(); }

void Route::start(const Settings& settings, bool requested, bool processorActive)
{
    if (!requested) return;
    const std::lock_guard lifecycle(lifecycle_);
    const auto current = state().phase;
    if (current == Phase::active || current == Phase::starting) return;
    if (worker_.joinable()) worker_.join();
    if (recoveryWorker_.valid()) recoveryWorker_.wait();

    const std::lock_guard lock(mutex_);
    if (processorActive) {
        state_.phase = Phase::failed;
        state_.reason = "The FxSound route or another audio processor is active.";
        return;
    }
    if (mode_ == Silence::none) {
        state_.phase = Phase::failed;
        state_.reason = "Session silencing is unproven. The route would play audio twice.";
        return;
    }
    settings_ = settings;
    published_ = true;
    stop_ = false;
    deviceEvent_ = DeviceEvent::unchanged;
    state_ = {Phase::starting, {}};
    try { worker_ = std::thread([this] { run(); }); }
    catch (...) { state_ = {Phase::failed, "Could not start the audio route worker."}; }
}

void Route::stop()
{
    const std::lock_guard lifecycle(lifecycle_);
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    if (worker_.joinable()) worker_.join();
    if (recoveryWorker_.valid()) recoveryWorker_.wait();
    // Preserve a recovery failure even after the switch is turned off.
    const std::lock_guard lock(mutex_);
    if (state_.reason != "Session restore pending. Restart EZ Sound to retry.") {
        const auto waiting = state_.waitingRestores;
        state_ = {};
        state_.waitingRestores = waiting;
    }
}

void Route::retryWaitingRestores()
{
    const std::lock_guard lifecycle(lifecycle_);
    const auto current = state();
    if (!current.waitingRestores || current.phase == Phase::starting || current.phase == Phase::active)
        return;
    if (recoveryWorker_.valid() && recoveryWorker_.wait_for(0ms) != std::future_status::ready)
        return;
    try {
        recoveryWorker_ = std::async(std::launch::async, [this] {
            try {
                auto io = factory_();
                const auto recovery = recoverJournal(*io);
                if (recovery.blocked) return;
                const std::lock_guard lock(mutex_);
                state_.waitingRestores = recovery.waiting.size();
                if (state_.reason == "Session restore pending. Restart EZ Sound to retry.") {
                    state_.phase = Phase::off;
                    state_.reason.clear();
                }
            } catch (...) {
                // The journal stays on disk for a later attempt.
            }
        });
    } catch (...) {
        // Leave the waiting state visible if the recovery worker cannot start.
    }
}

void Route::publish(const Settings& settings)
{
    const std::lock_guard lock(mutex_);
    if (stop_ || state_.phase == Phase::off || state_.phase == Phase::failed) return;
    settings_ = settings;
    published_ = true;
}

State Route::state() const
{
    const std::lock_guard lock(mutex_);
    return state_;
}

void Route::setState(State next)
{
    const std::lock_guard lock(mutex_);
    state_ = std::move(next);
}

void Route::deviceChanged(DeviceEvent event)
{
    {
        const std::lock_guard lock(mutex_);
        if (deviceEvent_ == DeviceEvent::unchanged) deviceEvent_ = event;
    }
    wake_.notify_one();
}

void Route::run()
{
    std::unique_ptr<Platform> io;
    State result;
    bool watchdog = false;
    bool journalTouched = false;
    bool originalsRestored = false;
    int skipped = 0;
    Recovery recovery;
    std::vector<Entry> journal;
    std::vector<Session> discarded;
    try {
        io = factory_();
        recovery = recoverJournal(*io);
        require(!recovery.blocked, "Session journal is damaged or recovery is pending.");
        io->open([this](DeviceEvent event) { deviceChanged(event); });
        const auto inventory = io->inventory();
        const auto apps = selectApps(inventory, skipped);
        require(!apps.empty(), "No eligible app is playing on the default output.");
        const auto watchdogStart = io->startWatchdog();
        require(watchdogStart != WatchdogStart::jobRestricted,
                "Windows job rules kept the recovery watchdog with EZ Sound. Saved sessions will be retried at startup.");
        require(watchdogStart == WatchdogStart::ready, "Could not arm the session recovery watchdog.");
        watchdog = true;

        const bool dynamic = io->supportsCaptureRelease();
        std::array<Capture, maxApps> captures{};
        std::vector<App> failedApps;
        std::exception_ptr appFailure;
        const auto contains = [](const auto& items, const auto& item) {
            return std::find(items.begin(), items.end(), item) != items.end();
        };
        const auto recoverSessions = [&](const std::vector<Session>& sessions) {
            auto known = recovery.waiting;
            const auto first = std::remove_if(journal.begin(), journal.end(), [&](const Entry& entry) {
                if (!contains(sessions, entry.session)) return false;
                known.push_back(entry);
                return true;
            });
            if (first != journal.end() || !discarded.empty()) {
                journal.erase(first, journal.end());
                recovery = recoverJournal(*io, journal, known, discarded);
            }
        };
        const auto release = [&](std::size_t slot) {
            io->releaseCapture(slot);
            auto& capture = captures[slot];
            recoverSessions(capture.held);
            capture = {};
        };
        const auto startCaptures = [&](const std::vector<App>& selected) {
            for (const auto& app : selected) {
                if (contains(failedApps, app) ||
                    std::any_of(captures.begin(), captures.end(), [&](const Capture& capture) {
                        return capture.app && sameCaptureRoot(*capture.app, app);
                    })) continue;
                const auto free = std::find_if(captures.begin(), captures.end(),
                    [](const Capture& capture) { return !capture.app; });
                if (free == captures.end()) return;
                const auto slot = static_cast<std::size_t>(free - captures.begin());
                try {
                    io->startCapture(slot, rootSession(app));
                    *free = {app, Clock::now()};
                } catch (...) {
                    if (!dynamic) throw;
                    appFailure = std::current_exception();
                    io->releaseCapture(slot);
                    failedApps.push_back(app);
                }
            }
        };
        startCaptures(apps);
        auto nextInventory = Clock::now();
        auto nextRecovery = nextInventory;
        for (;;) {
            Settings settings;
            bool publish = false;
            {
                std::unique_lock lock(mutex_);
                wake_.wait_for(lock, 2ms, [this] { return stop_ || deviceEvent_ != DeviceEvent::unchanged; });
                if (const auto* reason = deviceReason(deviceEvent_))
                    throw std::runtime_error(std::string(reason) + " Turn the switch off and on to restart.");
                if (stop_) break;
                publish = published_;
                if (publish) settings = settings_;
                published_ = false;
            }
            require(io->watchdogAlive(), "The session recovery watchdog exited.");
            if (publish) io->publish(settings);
            const auto now = Clock::now();
            if ((!recovery.waiting.empty() || recovery.blocked) && now >= nextRecovery) {
                recovery = recoverJournal(*io, journal, recovery.waiting, discarded);
                if (!dynamic)
                    require(!recovery.blocked, "Session journal is damaged or recovery is pending.");
                nextRecovery = now + 250ms;
            }
            if (now >= nextInventory) {
                const auto current = io->inventory();
                int currentSkipped = 0;
                require(current.source == inventory.source,
                        "Default output changed. Turn the switch off and on to restart.");
                const auto selected = selectApps(current, currentSkipped);
                if (dynamic) {
                    failedApps.erase(std::remove_if(failedApps.begin(), failedApps.end(),
                        [&](const App& app) { return !contains(selected, app); }), failedApps.end());
                    for (std::size_t slot = 0; slot < captures.size(); ++slot) {
                        auto& capture = captures[slot];
                        auto& app = capture.app;
                        if (!app) continue;
                        const auto next = std::find_if(selected.begin(), selected.end(), [&](const App& candidate) {
                            return sameCaptureRoot(*app, candidate);
                        });
                        const bool stillPlaying = next != selected.end();
                        const bool paused = !stillPlaying &&
                            std::all_of(app->sessions.begin(), app->sessions.end(),
                            [&](const Session& session) { return io->sessionInactive(session); });
                        const bool conflict = !stillPlaying &&
                            std::any_of(selected.begin(), selected.end(), [&](const App& next) {
                                return under(next.root, app->root, current.processes) ||
                                       under(app->root, next.root, current.processes);
                            });
                        if ((!stillPlaying && !paused) || conflict) {
                            release(slot);
                            continue;
                        }
                        if (stillPlaying) {
                            app->sessions = next->sessions;
                            std::vector<Session> closed;
                            for (const auto& session : capture.held) {
                                if (!contains(app->sessions, session) && !io->sessionInactive(session))
                                    closed.push_back(session);
                            }
                            if (!closed.empty()) {
                                recoverSessions(closed);
                                capture.held.erase(std::remove_if(capture.held.begin(), capture.held.end(),
                                    [&](const Session& session) { return contains(closed, session); }), capture.held.end());
                            }
                        }
                        const bool changed = std::any_of(journal.begin(), journal.end(), [&](const Entry& entry) {
                            if (!contains(capture.held, entry.session)) return false;
                            const auto currentLevel = io->readLevel(entry.session);
                            return currentLevel.status != ReadStatus::present ||
                                   !matchesLevel(currentLevel.level, entry.applied, entry.before, LevelCheck::changedProperty) ||
                                   (mode_ == Silence::sessionVolume && currentLevel.level.mute != entry.applied.mute);
                        });
                        if (changed) {
                            appFailure = std::make_exception_ptr(
                                std::runtime_error("An original audio session changed while routed."));
                            failedApps.push_back(*app);
                            release(slot);
                        }
                    }
                    startCaptures(selected);
                } else {
                    if (selected != apps) {
                        auto playing = apps;
                        for (auto& app : playing) {
                            app.sessions.erase(std::remove_if(app.sessions.begin(), app.sessions.end(),
                                [&](const Session& session) { return io->sessionInactive(session); }),
                                app.sessions.end());
                        }
                        playing.erase(std::remove_if(playing.begin(), playing.end(),
                            [](const App& app) { return app.sessions.empty(); }), playing.end());
                        require(selected == playing,
                                "Playback sessions changed. Turn the switch off and on to restart.");
                    }
                    for (const auto& entry : journal) {
                        const auto currentLevel = io->readLevel(entry.session);
                        require(currentLevel.status == ReadStatus::present &&
                                (mode_ == Silence::sessionVolume
                                    ? currentLevel.level.mute == entry.applied.mute &&
                                      sameTrialVolume(currentLevel.level.volume, entry.applied.volume)
                                    : currentLevel.level == entry.applied),
                                "An original audio session changed while routed.");
                    }
                }
                skipped = currentSkipped;
                nextInventory = now + 20ms;
            }
            int routed = 0;
            for (std::size_t slot = 0; slot < captures.size(); ++slot) {
                auto& capture = captures[slot];
                if (!capture.app) continue;
                try {
                    const auto packet = io->pumpCapture(slot);
                    const auto sampleTime = Clock::now();
                    if (packet.delivered) capture.lastSample = sampleTime;
                    if (sampleTime - capture.lastSample >= stallLimit) {
                        const auto& sessions = capture.app->sessions;
                        require(std::all_of(sessions.begin(), sessions.end(),
                                    [&](const Session& session) { return io->sessionInactive(session); }),
                                "App capture failed or stalled for 200 ms.");
                        capture.lastSample = sampleTime;
                    }
                    capture.seenSamples |= packet.audible;
                    const auto waitingForRestore = std::any_of(recovery.waiting.begin(), recovery.waiting.end(),
                        [&](const Entry& entry) {
                            return std::any_of(capture.app->sessions.begin(), capture.app->sessions.end(),
                                [&](const Session& session) {
                                    return !session.identifier.empty() && session.identifier == entry.session.identifier &&
                                           session.endpoint == entry.session.endpoint;
                                });
                        });
                    const auto& sessions = capture.app->sessions;
                    const bool needsHandoff = std::any_of(sessions.begin(), sessions.end(),
                        [&](const Session& session) { return !contains(capture.held, session); });
                    const bool recoveryReady = !recovery.blocked && !waitingForRestore;
                    require(!capture.routed || !needsHandoff || recoveryReady,
                            "A new session is waiting for recovery.");
                    if (needsHandoff && recoveryReady && capture.seenSamples && io->primed(slot)) {
                        std::vector<Entry> entries;
                        float makeup = capture.makeup;
                        for (const auto& session : sessions) {
                            if (contains(capture.held, session)) continue;
                            Session current;
                            require(!session.identifier.empty() &&
                                    io->findSuccessor(session, current) == ReadStatus::present &&
                                    current == session,
                                    "An original audio session has no unique recovery identifier.");
                            const auto sameIdentifier = [&](const Entry& entry) {
                                return entry.session.endpoint == session.endpoint &&
                                       entry.session.identifier == session.identifier;
                            };
                            require(std::none_of(recovery.waiting.begin(), recovery.waiting.end(), sameIdentifier) &&
                                    std::none_of(journal.begin(), journal.end(), sameIdentifier) &&
                                    std::none_of(entries.begin(), entries.end(), sameIdentifier),
                                    "An original audio session already has a recovery entry.");
                            const auto before = io->readLevel(session);
                            require(before.status == ReadStatus::present && !before.level.mute &&
                                    before.level.volume > trialVolume,
                                    "An original session is unavailable, muted or already quiet.");
                            if (mode_ == Silence::sessionVolume) {
                                const auto gain = before.level.volume / trialVolume;
                                require((!capture.routed && entries.empty()) || makeup == gain,
                                        "Sessions in this process tree need different make-up gains.");
                                makeup = gain;
                            }
                            entries.push_back({session, before.level, silenced(before.level, mode_)});
                        }
                        for (const auto& entry : entries) {
                            auto saved = recovery.waiting;
                            saved.insert(saved.end(), journal.begin(), journal.end());
                            saved.push_back(entry);
                            journalTouched = true;
                            if (!io->writeJournal(saved)) {
                                discarded.push_back(entry.session);
                                throw std::runtime_error("Could not record the original session state.");
                            }
                            discarded.erase(std::remove(discarded.begin(), discarded.end(), entry.session), discarded.end());
                            journal.push_back(entry);
                            capture.held.push_back(entry.session);
                            const auto write = io->setLevel(entry.session, entry.before, entry.applied, LevelCheck::both);
                            if (write == LevelWrite::changed) {
                                discarded.push_back(entry.session);
                                journal.pop_back();
                                capture.held.pop_back();
                            }
                            require(write == LevelWrite::written,
                                    write == LevelWrite::changed ? "An original session changed during handoff." :
                                                                  "Could not silence an original session.");
                        }
                        if (!capture.routed) {
                            io->setMakeup(slot, makeup);
                            io->fadeIn(slot);
                            capture.makeup = makeup;
                            capture.routed = true;
                        }
                    }
                } catch (...) {
                    if (!dynamic) throw;
                    appFailure = std::current_exception();
                    failedApps.push_back(*capture.app);
                    release(slot);
                }
                routed += capture.routed;
            }
            const bool allFailed = !failedApps.empty() && std::none_of(captures.begin(), captures.end(),
                [](const Capture& capture) { return capture.app.has_value(); });
            if (allFailed) std::rethrow_exception(appFailure);
            io->render();
            State current{routed ? Phase::active : Phase::starting, {}, routed, skipped};
            current.waitingRestores = recovery.waiting.size();
            setState(std::move(current));
        }
        if (journalTouched) io->fadeOut();
    } catch (const std::exception& error) {
        result = {Phase::failed, error.what(), 0, skipped};
    } catch (...) {
        result = {Phase::failed, "Audio route failed.", 0, skipped};
    }

    if (io) {
        io->stopRender();
        try {
            if (journalTouched || !recovery.waiting.empty()) {
                journal.insert(journal.end(), recovery.waiting.begin(), recovery.waiting.end());
                recovery = recoverJournal(*io, {}, journal, discarded);
            }
            originalsRestored = !recovery.blocked;
        } catch (...) { originalsRestored = false; }
        if (originalsRestored && watchdog) {
            if (recovery.waiting.empty()) io->dismissWatchdog();
            else io->retireWatchdog();
        }
        if (!originalsRestored)
            result = {Phase::failed, "Session restore pending. Restart EZ Sound to retry.", 0, skipped};
    }
    io.reset();
    result.waitingRestores = recovery.waiting.size();
    setState(std::move(result));
}
} // namespace ez::ownaudio
