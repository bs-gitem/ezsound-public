// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Route.h"
#if defined(_WIN32) && defined(_MSC_VER)
#include "Watchdog.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>

using namespace ez::ownaudio;
using namespace std::chrono_literals;

namespace {
void check(bool ok, const char* reason)
{
    if (!ok) throw std::runtime_error(reason);
}

template<class Predicate>
void await(Predicate predicate, const char* reason)
{
    const auto deadline = Clock::now() + 3s;
    while (!predicate()) {
        check(Clock::now() < deadline, reason);
        std::this_thread::sleep_for(1ms);
    }
}

Session session(Process pid, const wchar_t* endpoint = L"default")
{
    const auto id = std::to_wstring(pid);
    return {pid, pid + 100, endpoint, id, id};
}

Inventory oneApp()
{
    return {90, L"default", {{90, 0}, {2, 0}}, {session(2)}};
}

struct Harness {
    std::mutex lock;
    std::vector<std::string> events;
    std::vector<Entry> journal;
    std::filesystem::path journalPath;
    Inventory sessions = oneApp();
    Level level{false, .8f};
    std::map<std::wstring, Level> extraLevels;
    std::atomic<bool> sample{true};
    std::atomic<bool> audible{true};
    std::atomic<bool> inactive{false};
    std::vector<std::wstring> inactiveSessions;
    std::atomic<unsigned> inventoryPolls{0};
    std::atomic<bool> alive{true};
    std::atomic<bool> failCapture{false};
    bool failCaptureStart = false;
    std::atomic<Process> failingProcess{0};
    std::atomic<Process> goneProcess{0};
    bool liveChanges = false;
    bool separateRender = false;
    std::atomic<unsigned> rendered{0};
    std::atomic<unsigned> resets{0};
    std::optional<float> volumeAtStop;
    bool roundTrialVolume = false;
    bool muteBeforeHandoffWrite = false;
    bool failAfterHandoffWrite = false;
    WatchdogStart watchdogStart = WatchdogStart::ready;
    bool damaged = false;
    ReadStatus sessionStatus = ReadStatus::present;
    std::optional<Session> returning;
    std::atomic<bool> returned{false};

    void add(std::string event) {
        const std::lock_guard guard(lock);
        events.push_back(std::move(event));
    }

    std::vector<std::string> takeEvents() {
        const std::lock_guard guard(lock);
        return events;
    }
};

class Fake final : public Platform {
public:
    explicit Fake(Harness& fixture) : h(fixture) {}
    void open(std::function<void(DeviceEvent)>) override {
        h.add("open");
        if (!h.separateRender) return;
        renderer = std::thread([this] {
            while (!renderStop) {
                renderResets.apply([&](std::size_t slot) noexcept {
                    prepared[slot] = 0;
                    ++h.resets;
                });
                ++h.rendered;
                std::this_thread::yield();
            }
        });
    }
    Inventory inventory() override {
        const std::lock_guard guard(h.lock);
        auto current = h.sessions;
        if (h.inactive) current.active.clear();
        current.active.erase(std::remove_if(current.active.begin(), current.active.end(),
            [&](const Session& id) { return isInactive(id); }), current.active.end());
        ++h.inventoryPolls;
        return current;
    }
    WatchdogStart startWatchdog() override { h.add("arm"); return h.watchdogStart; }
    bool watchdogAlive() const override { return h.alive; }
    void dismissWatchdog() noexcept override { h.add("dismiss"); }
    void retireWatchdog() noexcept override { h.add("retire"); }
    bool supportsCaptureRelease() const noexcept override { return h.liveChanges; }
    void startCapture(std::size_t slot, const Session& id) override {
        if (h.failCaptureStart) throw std::runtime_error("capture start failed");
        if (h.separateRender) {
            await([&] { return !renderResets.pending(slot); }, "render never acknowledged release");
            check(prepared[slot] == 0, "slot reused before render reset");
            prepared[slot] = id.pid;
        }
        captured[slot] = id.pid;
        h.add("capture " + std::to_string(id.pid));
    }
    void releaseCapture(std::size_t slot) noexcept override {
        h.add("release " + std::to_string(captured[slot]));
        captured[slot] = 0;
        if (h.separateRender) renderResets.request(slot);
    }
    bool sessionInactive(const Session& id) override {
        const std::lock_guard guard(h.lock);
        return isInactive(id);
    }
    CapturePacket pumpCapture(std::size_t slot) override {
        if (h.failCapture || h.failingProcess == captured[slot]) throw std::runtime_error("capture failed");
        if (!h.sample) return {};
        const auto audible = h.audible.load();
        if (audible && !sawSample) h.add("samples");
        sawSample |= audible;
        return {true, audible};
    }
    bool primed(std::size_t) const override { return true; }
    void setMakeup(std::size_t, float gain) override {
        h.add(gain == 1 ? "unity" : gain == .8f / trialVolume ? "makeup" : "incorrect gain");
    }
    void fadeIn(std::size_t) override { h.add("fade in"); }
    void fadeOut() override { h.add("fade out"); }
    void stopRender() noexcept override {
        renderStop = true;
        if (renderer.joinable()) renderer.join();
        h.add("stop render");
        const std::lock_guard guard(h.lock);
        if (h.volumeAtStop) h.level.volume = *h.volumeAtStop;
    }
    void render() override {}
    void publish(const Settings&) override {}
    bool readJournal(std::vector<Entry>& entries) override {
        h.add("read journal");
        if (!h.journalPath.empty()) {
            std::ifstream file(h.journalPath, std::ios::binary);
            if (!file) {
                entries.clear();
                return !std::filesystem::exists(h.journalPath);
            }
            return decodeJournal(std::string(std::istreambuf_iterator<char>(file), {}), entries);
        }
        entries = h.journal;
        return !h.damaged;
    }
    bool writeJournal(const std::vector<Entry>& entries) override {
        h.add(entries.empty() ? "clear journal" : "write journal");
        if (!h.journalPath.empty()) {
            std::ofstream file(h.journalPath, std::ios::binary | std::ios::trunc);
            file << encodeJournal(entries);
            file.close();
            return file.good();
        }
        h.journal = entries;
        return true;
    }
    Reading readLevel(const Session& id) override {
        const std::lock_guard guard(h.lock);
        if (h.goneProcess == id.pid) return {ReadStatus::gone, {}};
        if (h.returning && id.identifier == h.returning->identifier) {
            if (!h.returned || !(id == *h.returning)) return {ReadStatus::gone, {}};
        }
        return {h.sessionStatus, level(id)};
    }
    ReadStatus findSuccessor(const Session& id, Session& successor) override {
        if (h.returning && id.identifier == h.returning->identifier) {
            if (!h.returned) return ReadStatus::gone;
            successor = *h.returning;
        } else {
            successor = id;
        }
        return ReadStatus::present;
    }
    LevelWrite setLevel(const Session& id, Level expected, Level next, LevelCheck comparison) override {
        h.add((next.mute || next.volume == trialVolume ? "silence " : "restore ") + std::to_string(id.pid));
        const std::lock_guard guard(h.lock);
        auto& current = level(id);
        if (comparison == LevelCheck::both && h.muteBeforeHandoffWrite) current.mute = true;
        if (!matchesLevel(current, expected, next, comparison)) return LevelWrite::changed;
        if (expected.mute != next.mute && expected.volume == next.volume)
            current.mute = next.mute;
        else if (expected.mute == next.mute && expected.volume != next.volume)
            current.volume = h.roundTrialVolume && next.volume == trialVolume
                ? std::nextafter(next.volume, 1.f) : next.volume;
        else
            return LevelWrite::failed;
        return comparison == LevelCheck::both && h.failAfterHandoffWrite ? LevelWrite::failed : LevelWrite::written;
    }

private:
    bool isInactive(const Session& id) const {
        return h.inactive || std::find(h.inactiveSessions.begin(), h.inactiveSessions.end(), id.instance) !=
                             h.inactiveSessions.end();
    }

    Level& level(const Session& id) {
        if (id.instance == L"2") return h.level;
        return h.extraLevels[id.instance];
    }
    Harness& h;
    bool sawSample = false;
    std::array<Process, maxApps> captured{};
    std::array<Process, maxApps> prepared{};
    RenderResets renderResets;
    std::atomic<bool> renderStop{false};
    std::thread renderer;
};
Route::Factory make(Harness& h)
{
    return [&h] { return std::make_unique<Fake>(h); };
}

bool ordered(const std::vector<std::string>& events, std::initializer_list<const char*> wanted)
{
    auto cursor = events.begin();
    for (const auto* event : wanted) {
        cursor = std::find(cursor, events.end(), event);
        if (cursor == events.end()) return false;
        ++cursor;
    }
    return true;
}

void active(Route& route)
{
    await([&] { return route.state().phase == Phase::active; }, "route never active");
}

void failed(Route& route)
{
    await([&] { return route.state().phase == Phase::failed; }, "route never failed");
}

void failedRoutePower()
{
    check(!routeOwnsPower(Phase::off) && !routeOwnsPower(Phase::failed),
          "an off or failed route captured the normal Power action");
    check(routeOwnsPower(Phase::starting) && routeOwnsPower(Phase::active),
          "a starting or active route did not handle its own Power action");
}

void disabledByDefault()
{
    Harness h;
    std::atomic<int> factories{0};
    Route route(Silence::sessionMute, [&] {
        ++factories;
        return std::make_unique<Fake>(h);
    });
    route.start({}, ownAudioDefaultEnabled);
    check(route.state().phase == Phase::off && factories == 0 && h.takeEvents().empty() &&
          h.level == Level{false, .8f}, "the default route started a worker, stream or session change");
}

void refusesProcessor()
{
    Harness h;
    Route route(Silence::sessionMute, make(h));
    route.start({}, true, true);
    check(route.state().phase == Phase::failed &&
          route.state().reason == "The FxSound route or another audio processor is active." &&
          h.takeEvents().empty(), "the route entered while another processor was active");
}

void startupRecoveryCall()
{
    Harness h;
    h.journal = {{session(2), {false, .8f}, {true, .8f}}};
    h.level = {true, .8f};
    Fake store(h);
    const auto recover = [&] { check(restoreJournal(store), "startup recovery failed"); };
    runStartupRecovery(false, false, false, false, recover);
    runStartupRecovery(true, true, false, false, recover);
    runStartupRecovery(true, false, true, false, recover);
    runStartupRecovery(true, false, false, true, recover);
    check(h.level.mute && h.takeEvents().empty(), "a fixture launch touched the recovery journal");
    runStartupRecovery(true, false, false, false, recover);
    check(!h.level.mute && h.journal.empty(), "live startup skipped recovery");
}

void twoSessions()
{
    Harness h;
    auto second = session(2);
    second.instance = L"2-other";
    second.identifier = L"2-other";
    h.sessions.active.push_back(second);
    h.extraLevels.emplace(second.instance, Level{false, .4f});
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    route.stop();
    const auto events = h.takeEvents();
    check(std::count(events.begin(), events.end(), "capture 2") == 1 &&
          std::count(events.begin(), events.end(), "silence 2") == 2 &&
          std::count(events.begin(), events.end(), "restore 2") == 2 &&
          h.level == Level{false, .8f} && h.extraLevels.at(second.instance) == Level{false, .4f},
          "two sessions in one app did not keep independent levels");
}

void none()
{
    Harness h;
    Route route(Silence::none, make(h));
    route.start({});
    check(route.state().phase == Phase::failed && h.takeEvents().empty(), "none opened its backend");
}

void order()
{
    Harness h;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    route.stop();
    const auto events = h.takeEvents();
    check(std::count(events.begin(), events.end(), "fade in") == 1, "duplicate or early fade");
    check(ordered(events, {"read journal", "open", "arm", "capture 2", "samples",
        "write journal", "silence 2", "fade in", "fade out", "stop render", "restore 2",
        "clear journal", "dismiss"}), "journal, samples, handoff or restoration out of order");
    check(h.level == Level{false, .8f}, "stop did not restore the original");
    check(route.state().phase == Phase::off, "route stayed on");
}

void stopRestore()
{
    Harness h;
    h.volumeAtStop = .3f;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    route.stop();
    check(h.level == Level{false, .3f} && h.journal.empty(),
          "stop did not restore mute and preserve the new volume");
}

void volume()
{
    Harness h;
    Route route(Silence::sessionVolume, make(h));
    route.start({});
    active(route);
    route.stop();
    check(ordered(h.takeEvents(), {"silence 2", "makeup", "fade in", "restore 2"}), "volume handoff or makeup incorrect");
    check(h.level == Level{false, .8f}, "volume was not restored");
}

void volumeReadback()
{
    Harness h;
    h.roundTrialVolume = true;
    Route route(Silence::sessionVolume, make(h));
    route.start({});
    active(route);
    route.stop();
    check(h.level == Level{false, .8f} && h.journal.empty(),
          "restore discarded a journal entry after a rounded trial-volume readback");

    Fake store(h);
    h.journal = {{session(2), {false, .8f}, {false, trialVolume}}};
    h.level = {false, .002f};
    check(restoreJournal(store) && h.level == Level{false, .002f} && h.journal.empty(),
          "restore overwrote a different user volume");
}

void loopGuard()
{
    Inventory inv{90, L"default", {{90, 1}, {91, 90}, {92, 91}, {1, 0}, {12, 0}, {13, 12},
                                   {14, 0}, {15, 14}, {22, 0}, {23, 22}},
                  {session(1), session(90), session(91), session(92), session(12), session(13),
                   session(14), session(15, L"other"), session(22), session(23)}};
    int skipped = 0;
    const auto apps = selectApps(inv, skipped);
    check(apps.size() == 2 && apps[0].root == 12 && apps[1].root == 22 &&
          apps[0].sessions.size() == 2, "own ancestry, other endpoints or overlapping capture admitted");
}

void cap()
{
    Harness h;
    for (Process i = 3; i <= 11; ++i) {
        h.sessions.processes.push_back({i, 0});
        h.sessions.active.push_back(session(i));
    }
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    const auto state = route.state();
    route.stop();
    const auto events = h.takeEvents();
    check(state.captured == 8 && state.skipped == 2, "route did not report two excluded apps");
    check(std::find(events.begin(), events.end(), "capture 10") == events.end() &&
          std::find(events.begin(), events.end(), "silence 10") == events.end() &&
          std::find(events.begin(), events.end(), "silence 11") == events.end(),
          "an app above the limit was captured or silenced");
}

void journal()
{
    Harness h;
    Fake store(h);
    h.journal = {{session(2), {false, .8f}, {true, .8f}}};
    h.level = {true, .8f};
    const auto encoded = encodeJournal(h.journal);
    std::vector<Entry> decoded;
    check(decodeJournal(encoded, decoded) && decoded.size() == 1 &&
          decoded.front().session == session(2) &&
          decoded.front().session.identifier == session(2).identifier && decoded.front().before == Level{false, .8f},
          "journal failed its round trip");
    auto corrupt = encoded;
    corrupt.back() = ' ';
    check(!decodeJournal(corrupt, decoded), "damaged journal accepted");

    h.damaged = true;
    check(!restoreJournal(store), "damaged journal was treated as clean");
    check(h.takeEvents() == std::vector<std::string>{"read journal"} && h.level.mute,
          "damaged journal touched a session");
    h.damaged = false;
    h.level.volume = .3f;
    check(restoreJournal(store) && h.level == Level{false, .3f} && h.journal.empty(),
          "mute restore did not preserve the new volume");

    h.journal = {{session(2), {false, .8f}, {false, trialVolume}}};
    h.level = {true, trialVolume};
    check(restoreJournal(store) && h.level == Level{true, .8f} && h.journal.empty(),
          "volume restore did not preserve the new mute");
}

void handoffLevelChanged()
{
    for (const bool userMuted : {true, false}) {
        Harness h;
        h.muteBeforeHandoffWrite = userMuted;
        h.failAfterHandoffWrite = !userMuted;
        Route route(Silence::sessionMute, make(h));
        route.start({});
        failed(route);
        route.stop();
        check(h.level.mute == userMuted,
              userMuted ? "cleanup undid a user mute" : "cleanup lost an uncertain handoff write");
        check(h.journal.empty(), "cleanup kept the handoff entry after resolution");
    }
}

void journalLostDuringRoute()
{
    struct Scratch {
        std::filesystem::path dir = std::filesystem::temp_directory_path() /
            ("ezroute-journal-" + std::to_string(Clock::now().time_since_epoch().count()));
        Scratch() { check(std::filesystem::create_directory(dir), "could not create test directory"); }
        ~Scratch() { std::error_code ignored; std::filesystem::remove_all(dir, ignored); }
    } scratch;
    std::string failures;
    for (const bool damage : {true, false}) {
        Harness h;
        h.journalPath = scratch.dir / (damage ? "damaged" : "deleted");
        Route route(Silence::sessionMute, make(h));
        route.start({});
        active(route);
        {
            const std::lock_guard guard(h.lock);
            check(h.level.mute && std::filesystem::exists(h.journalPath), "test did not reach silencing");
        }
        if (damage) {
            std::ofstream file(h.journalPath, std::ios::trunc);
            file << "invalid journal";
            file.close();
            check(file.good(), "could not damage the active journal");
        } else {
            check(std::filesystem::remove(h.journalPath), "could not delete the active journal");
        }
        route.stop();
        if (!(h.level == Level{false, .8f})) {
            failures += damage ? " damaged journal stranded a muted session" :
                                 " deleted journal stranded a muted session";
            continue;
        }
        std::ifstream file(h.journalPath, std::ios::binary);
        std::vector<Entry> pending;
        check(decodeJournal(std::string(std::istreambuf_iterator<char>(file), {}), pending) && pending.empty(),
              "stop did not repair the active journal");
    }
    check(failures.empty(), failures.c_str());
}

void missingSession()
{
    for (const auto status : {ReadStatus::gone, ReadStatus::unavailable}) {
        Harness h;
        Fake store(h);
        auto original = session(2);
        original.identifier.clear();
        h.journal = {{original, {false, .8f}, {true, .8f}}};
        h.level = {true, .8f};
        h.sessionStatus = status;
        check(!restoreJournal(store) && h.journal.size() == 1,
              status == ReadStatus::gone ? "expired session lost its recovery entry"
                                        : "unavailable session lost its recovery entry");
        check(h.takeEvents() == std::vector<std::string>{"read journal"} && h.level.mute,
              "recovery wrote an absent session or changed the journal");
    }
}

void returningSession()
{
    Harness h;
    auto original = session(5);
    auto successor = session(6);
    successor.identifier = original.identifier;
    original.ownerImage = successor.ownerImage = L"original image";
    h.returning = successor;
    h.journal = {{original, {false, .7f}, {true, .7f}}};
    h.extraLevels.emplace(L"6", Level{true, .3f});

    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    check(route.state().waitingRestores == 1, "waiting entry blocked a new route or disappeared");
    h.returned = true;
    await([&] { return route.state().waitingRestores == 0; }, "running route did not recover a returning app");
    route.stop();
    check(h.extraLevels.at(L"6") == Level{false, .3f} && h.journal.empty(),
          "running route did not restore only the returned app's mute");

    h.returned = false;
    h.extraLevels.at(L"6") = {true, .4f};
    h.journal = {{original, {false, .7f}, {true, .7f}}};
    route.start({});
    active(route);
    route.stop();
    check(route.state().waitingRestores == 1, "stopping lost the waiting entry");
    h.returned = true;
    route.retryWaitingRestores();
    await([&] { return route.state().waitingRestores == 0; }, "stopped route did not recover a returning app");
    route.stop();
    check(h.extraLevels.at(L"6") == Level{false, .4f} && h.journal.empty(),
          "recovery after stop did not find the new session instance");

    h.extraLevels.at(L"6") = {true, .5f};
    const auto disk = encodeJournal({{original, {false, .7f}, {true, .7f}}});
    check(decodeJournal(disk, h.journal), "restart could not read the identifier");
    Fake restarted(h);
    check(restoreJournal(restarted) && h.extraLevels.at(L"6") == Level{false, .5f} && h.journal.empty(),
          "recovery after restart did not find the new session instance");

    h.journal = {{original, {false, .7f}, {true, .7f}}};
    h.extraLevels.at(L"6") = {false, .2f};
    const auto before = h.takeEvents().size();
    const auto restored = restoreJournal(restarted);
    auto events = h.takeEvents();
    events.erase(events.begin(), events.begin() + before);
    check(restored && h.extraLevels.at(L"6") == Level{false, .2f} && h.journal.empty() &&
          events == std::vector<std::string>{"read journal", "clear journal"},
          "recovery overwrote a user change to the returned app");
}

void successorOwner()
{
    for (const auto originalImage : {L"original image", L""}) {
        Harness h;
        auto original = session(5);
        auto successor = session(6);
        original.ownerImage = originalImage;
        successor.ownerImage = L"different image";
        successor.identifier = original.identifier;
        h.returning = successor;
        h.returned = true;
        h.journal = {{original, {false, .7f}, {true, .7f}}};
        h.extraLevels.emplace(L"6", Level{true, .3f});

        Fake store(h);
        const auto recovery = recoverJournal(store);
        check(h.extraLevels.at(L"6").mute, "restore changed a different owner with the same identifier");
        check(!recovery.blocked && recovery.waiting.size() == 1 && h.journal.size() == 1,
              "an unproved successor discarded or blocked the waiting entry");
    }
}

void staleSuccessorValue()
{
    Harness h;
    auto original = session(5);
    auto successor = session(6);
    successor.identifier = original.identifier;
    original.ownerImage = successor.ownerImage = L"original image";
    h.returning = successor;
    h.extraLevels.emplace(L"6", Level{false, .3f});
    h.journal = {{original, {false, .7f}, {false, trialVolume}}};
    Fake store(h);
    const auto waiting = recoverJournal(store);
    check(waiting.waiting.size() == 1 && waiting.waiting.front().waitingSince > 0,
          "the absent session did not start the waiting period");
    const auto disk = encodeJournal(h.journal);
    check(decodeJournal(disk, h.journal) && h.journal.front().waitingSince == waiting.waiting.front().waitingSince,
          "restart lost the start of the waiting period");

    h.journal.front().waitingSince = 1;
    h.extraLevels.at(L"6").volume = trialVolume;
    h.returned = true;
    check(restoreJournal(store) && h.extraLevels.at(L"6").volume == .7f && h.journal.empty(),
          "an old entry did not restore a proved successor at the exact trial volume");
}

void waitingEntryExpires()
{
    for (const auto status : {ReadStatus::present, ReadStatus::gone, ReadStatus::unavailable}) {
        Harness h;
        h.level = {true, .8f};
        h.journal = {{session(2), {false, .8f}, {true, .8f}, 1}};
        h.sessionStatus = status;
        Fake store(h);
        const auto active = h.journal;
        const auto live = recoverJournal(store, active);
        check(!live.blocked && live.waiting.empty() && h.journal.size() == 1,
              "waiting deadline removed an active handoff");

        const auto disk = encodeJournal(h.journal);
        check(decodeJournal(disk, h.journal), "restart could not read the old mute entry");
        const auto recovery = recoverJournal(store);
        check(!recovery.blocked && recovery.waiting.size() == 1 && h.journal.size() == 1,
              "recovery lost or blocked an old mute entry");
        check(h.level.mute && h.takeEvents() == std::vector<std::string>{"read journal", "read journal"},
              "recovery wrote an old mute entry");

        h.sessionStatus = ReadStatus::present;
        h.level.mute = false;
        check(restoreJournal(store) && h.journal.empty() && !h.level.mute,
              "the old entry survived after the mute changed");
    }

    Harness legacy;
    Fake store(legacy);
    auto original = session(2);
    original.identifier.clear();
    legacy.journal = {{original, {false, .8f}, {true, .8f}}};
    legacy.sessionStatus = ReadStatus::unavailable;
    auto pending = recoverJournal(store).waiting;
    check(pending.size() == 1 && pending.front().waitingSince > 0,
          "legacy recovery did not time the in-memory wait");
    pending.front().waitingSince = 1;
    const auto expired = recoverJournal(store, {}, pending);
    check(!expired.blocked && expired.waiting.size() == 1 && legacy.journal.size() == 1,
          "legacy recovery did not use its in-memory deadline");
}

void lateRestartVolume()
{
    Harness h;
    h.level = {false, trialVolume};
    const auto disk = encodeJournal({{session(2), {false, .8f}, h.level, 1}});
    check(decodeJournal(disk, h.journal), "restart could not read the old volume entry");
    Fake store(h);
    check(restoreJournal(store) && h.level == Level{false, .8f} && h.journal.empty(),
          "restart did not restore the original session at the trial volume");
}

void lateReturningSession()
{
    for (const auto mode : {Silence::sessionVolume, Silence::sessionMute}) {
        Harness h;
        auto original = session(5);
        auto successor = session(6);
        successor.identifier = original.identifier;
        original.ownerImage = successor.ownerImage = L"original image";
        const Level before{false, .7f};
        const auto applied = mode == Silence::sessionVolume ? Level{false, trialVolume} : Level{true, .7f};
        h.returning = successor;
        h.extraLevels.emplace(L"6", applied);
        h.journal = {{original, before, applied, 1}};

        Route route(mode, make(h));
        route.start({});
        active(route);
        check(route.state().waitingRestores == 1, "old entry blocked the new route or disappeared");
        h.returned = true;
        if (mode == Silence::sessionVolume)
            await([&] { return route.state().waitingRestores == 0; }, "old volume was not restored after reopening");
        route.stop();

        if (mode == Silence::sessionVolume) {
            check(h.extraLevels.at(L"6") == before && h.journal.empty(), "late volume recovery was incomplete");
        } else {
            check(route.state().waitingRestores == 1 && h.journal.size() == 1 &&
                  h.extraLevels.at(L"6") == applied, "late mute recovery wrote or discarded the mute");
            h.extraLevels.at(L"6").mute = false;
            route.retryWaitingRestores();
            await([&] { return route.state().waitingRestores == 0; }, "changed mute stayed pending");
            route.stop();
            check(h.journal.empty() && h.extraLevels.at(L"6") == before,
                  "recovery did not clear the entry after the user unmuted");
        }
    }
}

void waitingClockRollback()
{
    Harness h;
    Fake store(h);
    constexpr auto future = std::numeric_limits<std::int64_t>::max();
    for (const auto applied : {Level{true, .8f}, Level{false, trialVolume}}) {
        h.level = applied;
        h.journal = {{session(2), {false, .8f}, applied, future}};
        h.sessionStatus = ReadStatus::unavailable;
        const auto pending = recoverJournal(store);
        check(!pending.blocked && pending.waiting.size() == 1 && h.journal.size() == 1 &&
              h.journal.front().waitingSince == future, "a clock rollback lost or blocked the entry");

        h.sessionStatus = ReadStatus::present;
        const auto recovery = recoverJournal(store);
        if (applied.mute)
            check(!recovery.blocked && recovery.waiting.size() == 1 && h.journal.size() == 1 && h.level == applied,
                  "a clock rollback changed or dropped an ambiguous mute");
        else
            check(!recovery.blocked && recovery.waiting.empty() && h.journal.empty() && h.level == Level{false, .8f},
                  "a clock rollback prevented restoration of the trial volume");
    }
}

void startup()
{
    Harness h;
    h.journal = {{session(2), {false, .8f}, {true, .8f}}};
    h.level = {true, .8f};
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    route.stop();
    check(ordered(h.takeEvents(), {"read journal", "restore 2", "clear journal", "open"}),
          "startup opened a stream before recovering the earlier journal");
}

void restrictedWatchdog()
{
    Harness h;
    h.watchdogStart = WatchdogStart::jobRestricted;
    h.goneProcess = 5;
    h.journal = {{session(5), {false, .4f}, {true, .4f}}};
    Route route(Silence::sessionMute, make(h));
    route.start({});
    failed(route);
    const auto state = route.state();
    const auto events = h.takeEvents();
    check(state.reason.find("Windows job rules") != std::string::npos &&
          state.reason.find("retried at startup") != std::string::npos && state.waitingRestores == 1,
          "job restriction did not explain how saved sessions will be recovered");
    check(h.journal.size() == 1 && h.level == Level{false, .8f} &&
          std::find(events.begin(), events.end(), "silence 2") == events.end(),
          "job restriction lost the saved journal or allowed new silencing");
}

void watchdog()
{
    Harness h;
    h.watchdogStart = WatchdogStart::failed;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    failed(route);
    auto events = h.takeEvents();
    check(std::find(events.begin(), events.end(), "silence 2") == events.end(),
          "silenced without an armed watchdog");
    route.stop();
    h.watchdogStart = WatchdogStart::ready;
    route.start({});
    active(route);
    h.alive = false;
    failed(route);
    check(h.level == Level{false, .8f}, "watchdog exit left the original silenced");
}

void watchdogRetainsWaiting()
{
    Harness h;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    h.goneProcess = 2;
    route.stop();
    const auto events = h.takeEvents();
    check(route.state().waitingRestores == 1 && h.journal.size() == 1,
          "stop lost the waiting original session");
    check(std::find(events.begin(), events.end(), "dismiss") == events.end(),
          "stop dismissed the watchdog with a waiting session");
}

void watchdogRetiresWithWaiting()
{
    Harness h;
    h.goneProcess = 5;
    h.journal = {{session(5), {false, .7f}, {true, .7f}, 1}};
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    const auto running = h.takeEvents();
    check(std::find(running.begin(), running.end(), "retire") == running.end(),
          "the watchdog retired while the route was running");
    route.stop();
    const auto stopped = h.takeEvents();
    check(route.state().waitingRestores == 1 && h.journal.size() == 1 &&
          ordered(stopped, {"stop render", "restore 2", "write journal", "retire"}) &&
          std::find(stopped.begin(), stopped.end(), "dismiss") == stopped.end(),
          "the watchdog did not retire after saving the waiting journal");
    Fake store(h);
    const auto restore = [&] { return restoreJournal(store); };
    check(finishWatchdog(WatchdogEvent::retired, restore) == 4 && h.takeEvents() == stopped,
          "the watchdog did not exit with the pending journal");
}

void packetLiveness()
{
    Harness h;
    h.audible = false;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    await([&] {
        const auto events = h.takeEvents();
        return std::find(events.begin(), events.end(), "capture 2") != events.end();
    }, "silent capture never started");
    std::this_thread::sleep_for(stallLimit + 40ms);
    check(route.state().phase == Phase::starting, "silence stalled capture or triggered handoff");
    h.audible = true;
    active(route);
    h.audible = false;
    std::this_thread::sleep_for(stallLimit + 40ms);
    check(route.state().phase == Phase::active, "silent packets stopped an active route");

    h.inactive = true;
    h.sample = false;
    std::this_thread::sleep_for(stallLimit + 40ms);
    check(route.state().phase == Phase::active, "a positively inactive session stopped the route");
    h.sample = true;
    h.inactive = false;
    route.stop();
}

void stall()
{
    Harness h;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    const auto start = Clock::now();
    h.sample = false;
    failed(route);
    const auto delay = Clock::now() - start;
    check(delay >= 175ms && delay < 850ms && h.level == Level{false, .8f},
          "capture stall did not restore near 200 ms");
}

void captureFailure()
{
    Harness h;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    h.failCapture = true;
    failed(route);
    check(h.level == Level{false, .8f}, "capture failure left the original silenced");
}

void allAppsFailed()
{
    for (const bool duringStart : {true, false}) {
        Harness h;
        h.liveChanges = true;
        h.failCaptureStart = duringStart;
        h.failCapture = !duringStart;
        h.sessions.processes.push_back({3, 0});
        h.sessions.active.push_back(session(3));

        Route route(Silence::sessionMute, make(h));
        route.start({});
        failed(route);
        const auto state = route.state();
        check(state.captured == 0 && state.reason == (duringStart ? "capture start failed" : "capture failed"),
              "failure did not retain the capture reason");
        check(h.level == Level{false, .8f} && h.journal.empty(), "failed apps changed the original audio level");
    }
}

void liveApps()
{
    Harness h;
    h.liveChanges = true;
    Route route(Silence::sessionMute, make(h));
    const auto captured = [&](int count) {
        await([&] {
            const auto state = route.state();
            return state.phase == Phase::active && state.captured == count;
        }, "route lost remaining apps or did not admit a new app");
    };
    const auto select = [&](std::initializer_list<Process> pids) {
        const std::lock_guard guard(h.lock);
        h.sessions = {90, L"default", {{90, 0}}, {}};
        for (const auto pid : pids) {
            h.sessions.processes.push_back({pid, 0});
            h.sessions.active.push_back(session(pid));
        }
    };
    route.start({});
    captured(1);
    select({2, 3});
    captured(2);
    select({2, 3, 4});
    captured(3);

    {
        const std::lock_guard guard(h.lock);
        h.level.volume = .3f;
    }
    select({2, 4});
    captured(2);
    h.failingProcess = 4;
    captured(1);
    route.stop();
    check(h.level == Level{false, .3f} && !h.extraLevels.at(L"3").mute && !h.extraLevels.at(L"4").mute &&
          h.journal.empty(), "join, leave or capture failure stranded a session");
    check(ordered(h.takeEvents(), {"silence 2", "silence 3", "silence 4", "release 3",
                                   "restore 3", "release 4", "restore 4", "restore 2"}),
          "capture release did not isolate the leaving or failed app");
}

void partialAppPause()
{
    Harness h;
    h.liveChanges = true;
    auto paused = session(2);
    paused.instance = paused.identifier = L"secondary";
    auto joined = session(2);
    joined.instance = joined.identifier = L"later";
    h.sessions.active.push_back(paused);
    h.extraLevels.emplace(paused.instance, Level{false, .7f});
    h.extraLevels.emplace(joined.instance, Level{false, .6f});

    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    auto polls = h.inventoryPolls.load();
    {
        const std::lock_guard guard(h.lock);
        h.inactiveSessions.push_back(paused.instance);
    }
    await([&] { return h.inventoryPolls > polls + 2; }, "route did not observe the paused session");
    {
        const std::lock_guard guard(h.lock);
        check(h.level.mute && h.extraLevels.at(paused.instance).mute, "a partial pause released a held session");
        h.inactiveSessions.clear();
        h.sessions.active.push_back(joined);
    }
    await([&] {
        const std::lock_guard guard(h.lock);
        return h.extraLevels.at(joined.instance).mute;
    }, "route did not hand off a new session in the existing capture");
    check(route.state().phase == Phase::active && route.state().captured == 1, "partial pause lost the app capture");
    route.stop();
    const auto events = h.takeEvents();
    check(std::count(events.begin(), events.end(), "capture 2") == 1 &&
          std::count(events.begin(), events.end(), "release 2") == 0,
          "partial pause or resume restarted the root capture");
    check(h.level == Level{false, .8f} && h.extraLevels.at(paused.instance) == Level{false, .7f} &&
          h.extraLevels.at(joined.instance) == Level{false, .6f} && h.journal.empty(),
          "stop stranded a session from the updated app");
}

void renderHandoff()
{
    Harness h;
    h.liveChanges = true;
    h.separateRender = true;
    Route route(Silence::sessionMute, make(h));
    for (const bool deviceChanged : {true, false}) {
        route.start({});
        active(route);
        const auto before = h.rendered.load();
        const auto resets = h.resets.load();
        {
            const std::lock_guard guard(h.lock);
            h.sessions.processes.push_back({3, 0});
            h.sessions.active.push_back(session(3));
        }
        await([&] { return route.state().captured == 2; }, "render worker prevented app join");
        {
            const std::lock_guard guard(h.lock);
            h.sessions.active.back() = session(4);
            h.sessions.processes.back() = {4, 0};
        }
        await([&] { return h.resets > resets; }, "render worker did not reset the departing slot");
        await([&] {
            const auto events = h.takeEvents();
            return std::find(events.begin(), events.end(), "silence 4") != events.end();
        }, "render worker did not let the next capture reuse the slot");
        check(h.rendered > before, "render worker stopped during control changes");
        if (deviceChanged) {
            route.deviceChanged(DeviceEvent::defaultChanged);
            failed(route);
        }
        route.stop();
        check(h.journal.empty() && !h.level.mute && !h.extraLevels.at(L"3").mute &&
              !h.extraLevels.at(L"4").mute, "render shutdown stranded a session");
        {
            const std::lock_guard guard(h.lock);
            h.sessions = oneApp();
            h.events.clear();
        }
    }
}

void device()
{
    for (const auto event : {DeviceEvent::defaultChanged, DeviceEvent::outputRemoved,
                             DeviceEvent::sleep, DeviceEvent::resume}) {
        Harness h;
        Route route(Silence::sessionMute, make(h));
        route.start({});
        active(route);
        route.deviceChanged(event);
        failed(route);
        check(h.level == Level{false, .8f}, "device or power change left the original silenced");
    }
}

void volumeJump()
{
    CaptureMakeup makeup;
    float left = .125f, right = -.25f;
    check(makeup.apply(left, right), "could not observe the pre-handoff level");
    const auto before = std::max(std::abs(left), std::abs(right));
    makeup.arm(512.f);
    left = before / 512.f;
    right = -left;
    check(makeup.apply(left, right) && left == before && right == -before,
          "ordinary attenuated capture was not restored");

    // No control poll between these two frames.
    left = .125f;
    right = -.4f;
    const auto safe = makeup.apply(left, right);
    check(std::max(std::abs(left), std::abs(right)) <= before, "volume jump exceeded the pre-jump output");
    check(!safe, "volume jump did not stop the trial");
    left = right = before / 512.f;
    check(makeup.apply(left, right) && left == 0 && right == 0, "make-up gain survived the jump");
}

void watchdogWait()
{
    Harness h;
    Fake store(h);
    h.journal = {{session(2), {false, .8f}, {true, .8f}}};
    h.level = {true, .8f};
    const auto restore = [&] { return restoreJournal(store); };
    check(finishWatchdog(WatchdogEvent::dismissed, restore) == 0 && h.level.mute &&
          h.takeEvents().empty(), "dismissal touched a session");
    check(finishWatchdog(WatchdogEvent::waitFailed, restore) == 2 && h.level.mute &&
          h.takeEvents().empty(), "failed wait touched a session");
    h.level.volume = .3f;
    check(finishWatchdog(WatchdogEvent::parentExited, restore) == 0 &&
          h.level == Level{false, .3f} && h.journal.empty(),
          "owner death did not restore mute and preserve the new volume");
}

void dspOwner()
{
    ez::RelayDspGate gate;
    check(gate.tryStartNormalEngine(), "normal DSP could not start");
    {
        const auto lock = gate.controlLock();
        check(!gate.claimRelay(true), "relay entered while normal DSP was running");
    }
    gate.setNormalEngine(false);
    {
        const auto lock = gate.controlLock();
        check(gate.claimRelay(true) && !gate.claimRelay(false), "two relays simultaneously owned DSP");
    }
    check(!gate.tryStartNormalEngine(), "normal DSP entered while the route owned DSP");
    {
        const auto lock = gate.controlLock();
        gate.releaseRelay();
    }
    check(gate.tryStartNormalEngine(), "route did not release DSP");
}

#if defined(_WIN32) && defined(_MSC_VER)
struct JobFixtureUnavailable : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void watchdogPrivateJob(DWORD flags, bool acceptsJob)
{
    namespace win = ez::ownaudio::wasapi;
    BOOL inJob = FALSE;
    check(IsProcessInJob(GetCurrentProcess(), nullptr, &inJob) != FALSE, "query the test process job");
    const auto job = win::requireHandle(CreateJobObjectW(nullptr, nullptr), "create the private job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = flags;
    check(SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE,
          "set private job limits");

    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    const auto parent = win::inheritableParent();
    const auto ready = win::requireHandle(CreateEventW(&inheritable, TRUE, FALSE, nullptr), "ready event");
    const auto dismiss = win::requireHandle(CreateEventW(&inheritable, TRUE, FALSE, nullptr), "dismiss event");
    const auto retire = win::requireHandle(CreateEventW(&inheritable, TRUE, FALSE, nullptr), "retire event");
    std::wstring image(32768, L'\0');
    const auto count = GetModuleFileNameW(nullptr, image.data(), static_cast<DWORD>(image.size()));
    check(count != 0 && count < image.size(), "get the test executable path");
    image.resize(count);
    const auto arg = [](HANDLE h) { return std::to_wstring(reinterpret_cast<UINT_PTR>(h)); };
    auto command = L"\"" + image + L"\" --watchdog-child " + arg(parent.get()) + L" " +
                   arg(ready.get()) + L" " + arg(dismiss.get()) + L":" + arg(retire.get());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &child)) {
        const auto error = GetLastError();
        if (inJob && (error == ERROR_ACCESS_DENIED || error == ERROR_NOT_ENOUGH_QUOTA))
            throw JobFixtureUnavailable("the test process job prevents starting a suspended child");
        check(false, "start the suspended helper");
    }

    const win::Handle process(child.hProcess), thread(child.hThread);
    const auto assigned = AssignProcessToJobObject(job.get(), process.get());
    const auto assignError = assigned ? ERROR_SUCCESS : GetLastError();
    const bool resumed = assigned && ResumeThread(thread.get()) != static_cast<DWORD>(-1);
    const HANDLE waits[] = {process.get(), ready.get()};
    const auto first = resumed ? WaitForMultipleObjects(2, waits, FALSE, 2000) : WAIT_FAILED;
    const auto readyState = WaitForSingleObject(ready.get(), 0);
    SetEvent(dismiss.get());
    if (!resumed || WaitForSingleObject(process.get(), 2000) != WAIT_OBJECT_0) {
        check(TerminateProcess(process.get(), 1) != FALSE ||
              WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0, "terminate the helper");
        check(WaitForSingleObject(process.get(), 2000) == WAIT_OBJECT_0, "wait for helper termination");
    }
    if (inJob && !assigned && (assignError == ERROR_ACCESS_DENIED || assignError == ERROR_NOT_ENOUGH_QUOTA))
        throw JobFixtureUnavailable("the test process job prevents assigning the helper to a private job");
    check(assigned != FALSE, "assign the helper to a private job");
    check(resumed, "resume the helper");
    DWORD code = 0;
    check(GetExitCodeProcess(process.get(), &code) != FALSE, "read the helper exit code");
    if (acceptsJob) {
        check(first == WAIT_OBJECT_0 + 1 && code == 0, "breakaway job must set ready and honor dismissal");
    } else {
        check(first == WAIT_OBJECT_0 && readyState == WAIT_TIMEOUT &&
              code == static_cast<DWORD>(win::watchdogJobRestricted),
              "restricted job must exit with watchdogJobRestricted without setting ready");
    }
}

void watchdogKillJob() { watchdogPrivateJob(JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK, false); }
void watchdogNoBreakawayJob() { watchdogPrivateJob(0, false); }
void watchdogBreakawayJob() { watchdogPrivateJob(JOB_OBJECT_LIMIT_BREAKAWAY_OK, true); }
#endif

void threads()
{
    Harness h;
    Route route(Silence::sessionMute, make(h));
    route.start({});
    active(route);
    std::thread settings([&] {
        for (int i = 0; i < 300; ++i) route.publish({});
    });
    std::thread changes([&] {
        for (int i = 0; i < 100; ++i) route.deviceChanged(DeviceEvent::defaultChanged);
    });
    std::thread stopping([&] {
        for (int i = 0; i < 25; ++i) route.stop();
    });
    for (int i = 0; i < 25; ++i) route.start({});
    stopping.join();
    changes.join();
    settings.join();
    route.stop();
    check(route.state().phase == Phase::off && h.level == Level{false, .8f}, "concurrent requests stranded a session");
}
} // namespace

int main(int argc, char** argv)
{
#if defined(_WIN32) && defined(_MSC_VER)
    if (argc == 5 && std::string(argv[1]) == "--watchdog-child") {
        const auto wide = [](const std::string& arg) { return std::wstring(arg.begin(), arg.end()); };
        return ez::ownaudio::wasapi::watchdogChild(wide(argv[2]).c_str(), wide(argv[3]).c_str(), wide(argv[4]).c_str(),
                                                   [] { return true; });
    }
#endif
    const std::pair<const char*, void (*)()> tests[] = {
#if defined(_WIN32) && defined(_MSC_VER)
        {"watchdog-kill-job", watchdogKillJob}, {"watchdog-no-breakaway-job", watchdogNoBreakawayJob},
        {"watchdog-breakaway-job", watchdogBreakawayJob},
#endif
        {"disabled-by-default", disabledByDefault}, {"refuses-processor", refusesProcessor},
        {"startup-recovery-call", startupRecoveryCall}, {"two-sessions", twoSessions},
        {"none", none}, {"failed-route-power", failedRoutePower}, {"order", order}, {"stop-restore", stopRestore}, {"volume", volume}, {"volume-readback", volumeReadback}, {"loop-guard", loopGuard},
        {"eight-app-limit", cap}, {"journal", journal}, {"journal-lost-during-route", journalLostDuringRoute}, {"handoff-level-changed", handoffLevelChanged}, {"missing-session", missingSession}, {"returning-session", returningSession}, {"successor-owner", successorOwner}, {"stale-successor-value", staleSuccessorValue}, {"waiting-entry-expires", waitingEntryExpires}, {"startup", startup}, {"watchdog", watchdog}, {"watchdog-retains-waiting", watchdogRetainsWaiting}, {"restricted-watchdog", restrictedWatchdog},
        {"packet-liveness", packetLiveness}, {"stall", stall}, {"capture-failure", captureFailure}, {"all-apps-failed", allAppsFailed}, {"live-apps", liveApps}, {"partial-app-pause", partialAppPause}, {"render-handoff", renderHandoff}, {"device-change", device},
        {"volume-jump", volumeJump}, {"watchdog-wait", watchdogWait}, {"dsp-owner", dspOwner}, {"threads", threads},
        {"late-restart-volume", lateRestartVolume}, {"late-returning-session", lateReturningSession},
        {"waiting-clock-rollback", waitingClockRollback}, {"watchdog-retires-with-waiting", watchdogRetiresWithWaiting}
    };
    bool ran = false;
    bool passed = true;
    for (const auto& test : tests) {
        if (argc > 1 && std::string(argv[1]) != test.first) continue;
        ran = true;
        try {
            test.second();
            std::cout << "PASS " << test.first << '\n';
#if defined(_WIN32) && defined(_MSC_VER)
        } catch (const JobFixtureUnavailable& error) {
            std::cout << "SKIP " << test.first << " " << error.what() << '\n';
#endif
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << test.first << " " << error.what() << '\n';
            passed = false;
        }
    }
    return ran && passed ? 0 : 1;
}
