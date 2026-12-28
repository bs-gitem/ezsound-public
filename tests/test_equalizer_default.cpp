// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-081: the take and give-back of the Windows default output, on a fake Windows. Opens no audio device.
// Run with tests/test_equalizer_default.py, which also plants the faults that must turn this red.
#include "EqualizerDefault.h"
#include "ezroute/ChildProcess.h"

#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace ez::eqdefault;

namespace {

int bad = 0;
void expect(bool ok, const std::string& what) {
    if (ok) return;
    std::printf("FAIL %s\n", what.c_str());
    bad = 1;
}

void watchdogJobFlags() {
    using ez::ownaudio::wasapi::helperJobIsHarmless;
    expect(helperJobIsHarmless(0x1800) &&
           helperJobIsHarmless(JOB_OBJECT_LIMIT_BREAKAWAY_OK) &&
           helperJobIsHarmless(JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK),
           "watchdog job flags allow breakaway without kill on close");
    expect(!helperJobIsHarmless(0x0), "watchdog job flags refuse no breakaway");
    expect(!helperJobIsHarmless(0x2000) && !helperJobIsHarmless(0x2000 | 0x1800),
           "watchdog job flags refuse kill on close");
}

struct Killed {};

struct World {
    std::wstring def[3] = {L"tv", L"desk", L"headset"};
    std::set<std::wstring> active = {L"tv", L"desk", L"headset", L"fx", L"page"};
    std::wstring page = L"page";
    std::string journal;
    bool hasJournal = false;
    std::set<std::uint32_t> running = {1};
    std::vector<std::string> log;
    std::vector<Role> setCalls;
    int steps = 0, killAt = 0, dismissed = 0, watchdogs = 0;
    std::set<std::string> fail;        // names of operations that refuse
    int otherLookups = 0;
    bool lies = false;                 // Windows accepts a switch and does not do it

    // A forced stop lands before or after any change of the world.
    void step() {
        if (++steps == killAt) throw Killed{};
    }
    bool clean() const { return def[0] == L"tv" && def[1] == L"desk" && !hasJournal; }
};

class Fake final : public Backend {
public:
    Fake(World& w, std::uint32_t pid) : world(w), me(pid) {}
    std::shared_ptr<void> lock() override {
        return world.fail.count("lock") ? nullptr : std::make_shared<int>(0);
    }
    bool readDefault(Role role, std::wstring& id) override {
        id = world.def[static_cast<int>(role)];
        return !world.fail.count("read") && !(world.hasJournal && world.fail.count("read after journal"));
    }
    bool setDefault(Role role, const std::wstring& id) override {
        world.setCalls.push_back(role);
        const std::string name = role == Role::console ? "console" :
                                 role == Role::multimedia ? "multimedia" : "communications";
        if (world.fail.count("set") || world.fail.count("set " + name)) return false;
        world.step();
        if (!world.lies) world.def[static_cast<int>(role)] = id;
        std::string narrow;
        for (const auto ch : id) narrow += static_cast<char>(ch);
        world.log.push_back("set " + name + " " + narrow);
        world.step();
        return true;
    }
    bool isFxSound(const std::wstring& id) override { return id.rfind(L"fx", 0) == 0; }
    bool fxSoundActive() override { return world.active.count(L"fx") != 0; }
    bool activeOutput(const std::wstring& id) override { return world.active.count(id) != 0; }
    bool usableOutput(const std::wstring& id) override { return activeOutput(id) && !isFxSound(id); }
    std::wstring pageOutput() override { return world.page; }
    std::wstring otherOutput() override {
        ++world.otherLookups;
        std::wstring id;
        if (readDefault(Role::communications, id) && usableOutput(id)) return id;
        for (const auto& output : world.active)
            if (usableOutput(output)) return output;
        return {};
    }
    void savePageOutput(const std::wstring& id) override { world.page = id; }
    Found readJournal(std::string& bytes) override {
        if (world.fail.count("journal read")) return Found::unreadable;
        bytes = world.journal;
        return world.hasJournal ? Found::yes : Found::none;
    }
    bool writeJournal(const std::string& bytes) override {
        if (world.fail.count("journal write")) return false;
        world.step();
        world.journal = bytes;
        world.hasJournal = true;
        world.log.push_back("journal");
        world.step();
        return true;
    }
    bool removeJournal() override {
        if (world.fail.count("journal remove")) return false;
        world.step();
        world.hasJournal = false;
        world.log.push_back("journal removed");
        world.step();
        return true;
    }
    Owner self() override { return {me, me * 100ull}; }
    bool alive(const Owner& owner) override {
        return world.running.count(owner.pid) && owner.created == owner.pid * 100ull;
    }
    bool startWatchdog() override {
        if (world.fail.count("watchdog")) return false;
        world.step();
        ++world.watchdogs;
        world.log.push_back("watchdog");
        world.step();
        return true;
    }
    void dismissWatchdog() override { ++world.dismissed; }

private:
    World& world;
    std::uint32_t me;
};

// A new process after the old one is gone: the watchdog, or the next start.
bool restart(World& world, bool lastTry = false) {
    world.running = {2};
    world.killAt = 0;
    Fake backend(world, 2);
    return EqualizerDefault(backend).recoverAtStartup(lastTry);
}

void takeAndOrder() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    expect(e.take(L"fx").empty() && e.held(), "take: it did not succeed");
    expect(w.def[0] == L"fx" && w.def[1] == L"fx", "take: both roles must play into FxSound");
    expect(w.log == std::vector<std::string>({"journal", "watchdog", "set console fx", "set multimedia fx"}),
           "take order: journal on disk, then watchdog ready, then the switch");
    Journal j;
    expect(decode(w.journal, j) && j.fx == L"fx" && j.old[0] == L"tv" && j.old[1] == L"desk" && j.owner.pid == 1,
           "take: the journal does not hold the old outputs and the owner");
    expect(e.giveBack() && w.clean() && !e.held() && w.dismissed == 1, "give back: not restored and dismissed");
}

void takeFailures() {
    for (const char* name : {"lock", "read", "journal write", "journal read", "watchdog", "set console",
                             "set multimedia", "readback"}) {
        World w;
        Fake b(w, 1);
        EqualizerDefault e(b);
        if (std::string(name) == "readback") w.lies = true;
        else w.fail = {name};
        const auto error = e.take(L"fx");
        expect(!error.empty() && !e.held(), std::string("take refused at ") + name);
        expect(w.clean(), std::string("take puts everything back after ") + name);
    }
    World w;
    Fake b(w, 1);
    expect(!EqualizerDefault(b).take(L"").empty() && w.clean() && w.log.empty(), "take with no FxSound endpoint");
}

void watchdogFirst() {
    World w;
    w.fail = {"watchdog"};
    Fake b(w, 1);
    EqualizerDefault e(b);
    expect(e.take(L"fx") == watchdogMessage, "no watchdog: take must refuse");
    for (const auto& line : w.log) expect(line.rfind("set ", 0) != 0, "no watchdog wait: a role was switched");
}

void abandonOnlyTriedRoles() {
    {
        World w;
        w.fail = {"watchdog", "read after journal"};
        Fake b(w, 1);
        expect(EqualizerDefault(b).take(L"fx") == watchdogMessage && w.setCalls.empty(),
               "no writes when the watchdog and later reads fail");
    }
    {
        World w;
        w.fail = {"set console", "read after journal"};
        Fake b(w, 1);
        EqualizerDefault(b).take(L"fx");
        expect(w.setCalls == std::vector<Role>({Role::console, Role::console}),
               "first switch failed: only the first role gets a second write attempt");
    }
}

void giveBackFailures() {
    for (const char* name : {"lock", "journal read", "read", "set", "journal remove", "readback"}) {
        World w;
        Fake b(w, 1);
        EqualizerDefault e(b);
        e.take(L"fx");
        if (std::string(name) == "readback") w.lies = true;
        else w.fail = {name};
        expect(!e.giveBack() && w.hasJournal && w.dismissed == 0,
               std::string("a failed give back keeps the journal and the watchdog: ") + name);
        w.fail.clear();
        w.lies = false;
        expect(e.giveBack() && w.clean(), std::string("the next give back restores after ") + name);
    }
}

void newerChoiceStays() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    w.def[1] = L"page";
    expect(e.changedByUser(), "a user change was not seen");
    expect(e.giveBack() && w.def[0] == L"tv" && w.def[1] == L"page" && !w.hasJournal,
           "a newer choice of the user was overwritten");
}

void reinstalledDriverGivesBack() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    w.def[0] = L"fx-new";
    w.def[1] = L"page";
    expect(e.giveBack() && w.def[0] == L"tv" && w.def[1] == L"page" && !w.hasJournal,
           "driver reinstall: restore from the new FxSound endpoint and keep the newer choice");
}

void outputGone() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    w.active.erase(L"tv");
    expect(e.giveBack() && w.def[0] == L"page" && w.def[1] == L"desk", "old output gone: use the page output");

    World none;
    Fake b2(none, 1);
    EqualizerDefault e2(b2);
    e2.take(L"fx");
    none.active = {L"fx"};
    expect(!e2.giveBack() && none.hasJournal && none.def[0] == L"fx", "no output: the journal must stay");
    none.active = {L"fx", L"tv", L"desk"};
    expect(e2.recoverAtStartup() && none.clean(), "a returned output is restored at the next try");

    World pending;
    Fake b3(pending, 1);
    EqualizerDefault e3(b3);
    e3.take(L"fx");
    pending.active = {L"fx"};
    e3.giveBack();
    pending.active = {L"fx", L"tv", L"desk"};
    expect(e3.take(L"fx").empty() && e3.giveBack() && pending.clean(),
           "a new take on a pending journal must keep the real old outputs");
}

struct HeadsetLoss : World {
    Fake backend{*this, 1};
    EqualizerDefault equalizer{backend};

    HeadsetLoss() {
        def[0] = def[1] = page = L"headset";
        active = {L"headset", L"speakers", L"fx"};
        expect(equalizer.take(L"fx").empty(), "headset setup: take must succeed");
        active.erase(L"headset");
        def[2] = L"speakers";                                      // Windows moves communications itself
        setCalls.clear();
    }
    bool bothOn(const wchar_t* id) const { return def[0] == id && def[1] == id; }
};

void headsetStaysAway() {
    HeadsetLoss w;
    auto& e = w.equalizer;
    expect(e.watch(false, [] {}) == Stop::stuck && w.bothOn(L"fx") && e.pending() && !e.movedToOther(),
           "headset loss: first check must wait on FxSound");
    expect(!e.recoverAtStartup() && w.bothOn(L"fx") && w.setCalls.empty() && w.otherLookups == 0,
           "headset loss: second check must wait on FxSound");
    expect(e.recoverAtStartup() && w.bothOn(L"speakers") && !w.hasJournal && w.dismissed == 1 &&
           !e.pending() && e.movedToOther() && w.otherLookups == 1 && w.page == L"headset",
           "headset loss: third check must move to speakers and finish");
    expect(w.setCalls == std::vector<Role>({Role::console, Role::multimedia}) && w.def[2] == L"speakers",
           "headset loss: communications must not be written");
    w.active.insert(L"headset");
    expect(e.recoverAtStartup() && w.bothOn(L"speakers") && w.setCalls.size() == 2 && e.movedToOther(),
           "headset returns after move: stay on speakers and keep the notice");
    expect(e.take(L"fx").empty() && !e.pending() && !e.movedToOther(),
           "headset loss: a new take clears the restore status");
}

void headsetReturnsInTime() {
    HeadsetLoss w;
    auto& e = w.equalizer;
    e.watch(false, [] {});
    e.recoverAtStartup();
    w.active.insert(L"headset");
    expect(e.recoverAtStartup() && w.bothOn(L"headset") && !e.pending() && !e.movedToOther() &&
           w.setCalls.size() == 2 && w.otherLookups == 0,
           "headset returns in time: restore it without trying speakers");

    HeadsetLoss again;
    auto& next = again.equalizer;
    next.watch(false, [] {});
    next.recoverAtStartup();
    expect(next.take(L"fx").empty() && !next.pending(), "headset loss: a new take clears pending");
    expect(next.watch(false, [] {}) == Stop::stuck && !next.recoverAtStartup() && again.bothOn(L"fx"),
           "headset loss after a new take: wait two more tries");
}

void headsetLastTry() {
    HeadsetLoss closing;
    closing.active.insert(L"desk");
    expect(closing.equalizer.giveBack(true) && closing.bothOn(L"speakers") && !closing.hasJournal &&
           closing.equalizer.movedToOther(), "headset loss on close: use communications on the first try");

    HeadsetLoss stopped;
    stopped.def[2] = L"fx";
    expect(restart(stopped, true) && stopped.bothOn(L"speakers") && !stopped.hasJournal &&
           stopped.def[2] == L"fx", "headset loss on restart: skip FxSound and find active speakers");

    for (const bool lastTry : {false, true}) {
        HeadsetLoss page;
        page.page = L"desk";
        page.active.insert(page.page);
        expect(page.equalizer.giveBack(lastTry) && page.bothOn(L"desk") &&
               !page.equalizer.movedToOther() && page.otherLookups == 0,
               "headset loss: page output must win on the first try");
    }
}

void headsetHasNoAlternative() {
    HeadsetLoss w;
    auto& e = w.equalizer;
    w.active.erase(L"speakers");
    expect(e.watch(false, [] {}) == Stop::stuck, "headset loss with no alternative: report stuck");
    for (int i = 0; i < 3; ++i)
        expect(!e.recoverAtStartup() && w.bothOn(L"fx") && w.hasJournal && w.dismissed == 0 && e.pending(),
               "headset loss with no alternative: keep waiting through four tries");
    expect(!e.giveBack(true) && w.bothOn(L"fx") && w.hasJournal && w.dismissed == 0 && e.pending() &&
           !e.movedToOther(), "headset loss with no alternative: last try still keeps the journal");
    w.active.insert(L"headset");
    expect(e.recoverAtStartup() && w.bothOn(L"headset") && !w.hasJournal && !e.pending() && !e.movedToOther(),
           "headset loss with no alternative: restore a returned headset");
}

void headsetUsesPeerChoice() {
    HeadsetLoss w;
    auto& e = w.equalizer;
    w.active.insert(L"tv");
    w.def[1] = L"tv";
    expect(e.watch(false, [] {}) == Stop::stuck && !e.recoverAtStartup() && w.def[0] == L"fx" &&
           w.def[1] == L"tv", "headset loss with a user choice: wait before using the peer role");
    expect(e.recoverAtStartup() && w.bothOn(L"tv") && e.movedToOther() && w.otherLookups == 0 &&
           w.setCalls == std::vector<Role>({Role::console}), "headset loss with a user choice: match the peer role");
}

void headsetSwitchFails() {
    for (const bool lies : {false, true}) {
        HeadsetLoss w;
        if (!lies) w.fail = {"set"};
        w.lies = lies;
        auto& e = w.equalizer;
        expect(!e.giveBack(true) && w.bothOn(L"fx") && w.hasJournal && w.dismissed == 0 && e.pending() &&
               !e.movedToOther() && w.otherLookups == 1,
               "headset fallback switch fails or lies: keep the journal and watchdog, look up speakers once");
    }
}

void headsetForcedStops() {
    HeadsetLoss count;
    const auto start = count.steps;
    expect(count.equalizer.giveBack(true) && count.steps - start == 6,
           "headset forced stop: cover both sides of each switch and journal removal");
    for (int at = 1; at <= count.steps - start; ++at) {
        HeadsetLoss w;
        w.killAt = w.steps + at;
        try {
            w.equalizer.giveBack(true);
        } catch (const Killed&) {}
        expect(restart(w, true) && w.bothOn(L"speakers") && !w.hasJournal,
               "headset forced stop: restore speakers at step " + std::to_string(at));
    }

    HeadsetLoss w;
    w.killAt = w.steps + 3;                                        // console switched, multimedia has not
    try {
        w.equalizer.giveBack(true);
    } catch (const Killed&) {}
    expect(w.def[0] == L"speakers" && w.def[1] == L"fx", "headset forced stop: stop between the role switches");
    w.active.insert(L"tv");
    w.def[2] = L"tv";
    expect(restart(w, true) && w.bothOn(L"speakers") && !w.hasJournal && w.def[2] == L"tv",
           "headset forced stop: both roles stay together after communications changes");
}

void headsetRejectedTries() {
    HeadsetLoss w;
    auto& e = w.equalizer;
    w.fail = {"lock"};
    expect(!e.giveBack() && !e.pending(), "headset busy lock: leave pending clear");
    w.fail.clear();
    expect(!e.giveBack() && e.pending(), "headset first accepted try: set pending");
    w.fail = {"lock"};
    expect(!e.giveBack() && e.pending(), "headset busy lock: leave pending set");
    w.fail = {"journal read"};
    expect(!e.giveBack() && e.pending(), "headset unreadable journal: leave pending set");
    w.fail.clear();

    const auto saved = w.journal;
    Journal journal;
    expect(decode(saved, journal), "headset owner test: decode the journal");
    journal.owner = {2, 200};
    w.running.insert(2);
    w.journal = encode(journal);
    expect(!e.giveBack() && e.pending(), "headset another owner: leave pending set");
    w.journal = saved;
    expect(!e.giveBack() && w.bothOn(L"fx") && e.pending() && w.otherLookups == 0,
           "headset rejected tries: second accepted try must still wait");
    expect(e.giveBack() && w.bothOn(L"speakers") && !e.pending(),
           "headset rejected tries: third accepted try restores");
}

void endWithRefusedRestore() {
    for (const char* name : {"lock", "journal read"}) {
        World w;
        Fake b(w, 1);
        EqualizerDefault e(b);
        e.take(L"fx");
        w.fail = {name};
        expect(e.watch(false, [] {}) == Stop::stuck && !e.held() && e.pending() && w.def[0] == L"fx",
               std::string("equalizer ended without a restore: it must stay pending after ") + name);
        w.fail.clear();
        expect(e.recoverAtStartup() && w.clean() && !e.pending(),
               std::string("equalizer ended without a restore: the regular check restores after ") + name);
    }
}

void fxWasDefaultAlready() {
    World w;
    w.def[0] = L"fx";
    Fake b(w, 1);
    EqualizerDefault e(b);
    Journal j;
    expect(e.take(L"fx").empty() && decode(w.journal, j) && j.old[0].empty() && j.old[1] == L"desk",
           "FxSound was stored as an old output");
    expect(w.log == std::vector<std::string>({"journal", "watchdog", "set multimedia fx"}),
           "take changed a role that already played into FxSound");
    expect(e.giveBack() && w.def[0] == L"page" && w.def[1] == L"desk", "that role must get the page output");
}

void damagedJournal() {
    World w;
    w.def[0] = w.def[1] = L"fx";
    w.journal = "EZEQ1 1\n1 100 0066 - -\n";
    w.hasJournal = true;
    expect(restart(w) && w.def[0] == L"page" && w.def[1] == L"page" && !w.hasJournal,
           "damaged journal: the page output must come back");
    Journal j;
    j.owner = {1, 100};
    j.fx = L"fx";
    j.old[0] = L"tv";
    auto bytes = encode(j);
    expect(decode(bytes, j), "a good journal does not decode");
    bytes.back() = 'x';
    expect(!decode(bytes, j), "a changed journal passes its checksum");
    j.old[0] = L"fx";
    expect(!decode(encode(j), j), "a journal may not name FxSound as the old output");
}

void secondInstance() {
    World w;
    Fake first(w, 1);
    EqualizerDefault e(first);
    e.take(L"fx");
    w.running = {1, 2};
    const auto before = w.log;
    Fake second(w, 2);
    EqualizerDefault other(second);
    expect(!other.recoverAtStartup() && !other.take(L"fx").empty() && w.log == before && w.def[0] == L"fx",
           "a second instance restored while the first one lives");
}

// Kill at every change from the journal write to the last read-back, and during the give back.
void forcedStops() {
    World count;
    {
        Fake b(count, 1);
        EqualizerDefault e(b);
        e.take(L"fx");
        e.giveBack();
    }
    expect(count.steps >= 12, "the forced stop test has too few steps");
    for (int at = 1; at <= count.steps; ++at) {
        World w;
        w.killAt = at;
        Fake b(w, 1);
        EqualizerDefault e(b);
        try {
            e.take(L"fx");
            e.giveBack();
        } catch (const Killed&) {}
        restart(w);
        expect(w.clean(), "start after a forced stop at step " + std::to_string(at));
    }
    World loss;
    Fake b(loss, 1);
    EqualizerDefault(b).take(L"fx");
    expect(restart(loss) && loss.clean(), "start after power loss");
}

void sessionEndAndOrder() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    bool restoredFirst = false;
    int stops = 0;
    const bool restored = e.release([&] { ++stops; restoredFirst = w.clean(); });
    expect(restored && stops == 1 && restoredFirst, "give back must run before the engine stops");
}

void engineOff() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    int stops = 0;
    bool restoredFirst = false;
    const auto stop = [&] { ++stops; restoredFirst = w.clean(); };
    expect(e.watch(true, stop) == Stop::no && stops == 0, "engine on: nothing may end");
    w.log.clear();
    expect(e.watch(false, stop) == Stop::engineOff && stops == 1 && restoredFirst,
           "engine power off: give back once, before the engine stops");
    expect(e.watch(false, stop) == Stop::no && stops == 1 &&
           w.log == std::vector<std::string>({"set console tv", "set multimedia desk", "journal removed"}),
           "engine power off: the give back ran more than once");
    expect(std::string(stopMessage(Stop::engineOff)) == "The output is busy or not there. Turn the equalizer on again.",
           "engine power off: wrong message");
    expect(e.take(L"fx").empty() && e.held(), "a new Power press after an engine power off must work");

    World stuck;
    Fake b2(stuck, 1);
    EqualizerDefault e2(b2);
    e2.take(L"fx");
    stuck.active = {L"fx"};
    expect(e2.watch(false, [] {}) == Stop::stuck && stuck.hasJournal, "no output left: say so and keep the journal");
}

void userChange() {
    World w;
    Fake b(w, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    w.def[0] = w.def[1] = L"page";
    expect(e.watch(true, [] {}) == Stop::userChanged && w.def[0] == L"page" && w.def[1] == L"page" && !w.hasJournal,
           "a user change must end the equalizer and stay");
}

void firstOutput() {
    World w;
    w.page.clear();
    Fake b(w, 1);
    EqualizerDefault(b).rememberFirstOutput();
    expect(w.page == L"desk", "first use: the present default is the user's choice");
    EqualizerDefault(b).rememberFirstOutput();
    w.def[1] = L"tv";
    EqualizerDefault(b).rememberFirstOutput();
    expect(w.page == L"desk", "a stored output was replaced");
    w.page.clear();
    w.def[1] = L"fx";
    EqualizerDefault(b).rememberFirstOutput();
    expect(w.page.empty(), "FxSound was remembered as the output");
}

// The driver install: `helper` stands for the elevated program, `during` for what happens in the wait after it.
template <class Helper, class During> int install(World& w, Helper helper, During during) {
    Fake b(w, 1);
    int pauses = 0;
    const int code = EqualizerDefault(b).keepOutputs(helper, [&] { during(++pauses); });
    expect(pauses <= 28, "install: the wait is not bounded");
    return code;
}

void driverInstall() {
    const auto untouched = [](const World& w) {
        return w.def[0] == L"tv" && w.def[1] == L"desk" && w.def[2] == L"headset";
    };
    const auto quiet = [](int) {};
    const auto moveAll = [](World& w) { w.def[0] = w.def[1] = w.def[2] = L"fx"; };

    World w;
    expect(install(w, [&] { moveAll(w); return 0; }, quiet) == 0 && untouched(w) && !w.hasJournal,
           "install: all three roles must come back");

    World late;
    late.active.erase(L"fx");
    install(late, [] { return 0; }, [&](int pause) {
        if (pause == 5) late.active.insert(L"fx");
        if (pause == 8) moveAll(late);
    });
    expect(untouched(late), "install: a late switch to the new endpoint must be put back");

    World failed;
    failed.active.erase(L"fx");
    expect(install(failed, [&] { moveAll(failed); return 30; }, quiet) == 30 && untouched(failed),
           "install failed: the roles must still come back");

    World choice;
    install(choice, [&] { choice.def[0] = L"fx"; choice.def[1] = L"page"; return 0; }, quiet);
    expect(choice.def[0] == L"tv" && choice.def[1] == L"page" && choice.def[2] == L"headset",
           "install choice: a newer choice of the user was overwritten");

    World already;
    already.def[2] = L"fx";
    install(already, [] { return 0; }, quiet);
    expect(already.def[2] == L"fx" && already.log.empty(), "install: a role on FxSound before must stay");

    World on;
    Fake b(on, 1);
    EqualizerDefault e(b);
    e.take(L"fx");
    expect(on.def[2] == L"headset", "the equalizer touched communications");
    on.log.clear();
    install(on, [] { return 0; }, quiet);
    expect(on.def[0] == L"fx" && on.def[1] == L"fx" && on.log.empty(), "install while on: nothing may change");

    World pressed;
    install(pressed, [] { return 0; }, [&](int pause) {
        if (pause != 1) return;
        Fake other(pressed, 1);
        EqualizerDefault(other).take(L"fx");
    });
    expect(pressed.def[0] == L"fx" && pressed.def[1] == L"fx", "install: Power pressed in the wait must stay on");
}

} // namespace

int main() {
    takeAndOrder();
    takeFailures();
    watchdogFirst();
    watchdogJobFlags();
    abandonOnlyTriedRoles();
    giveBackFailures();
    newerChoiceStays();
    reinstalledDriverGivesBack();
    outputGone();
    headsetStaysAway();
    headsetReturnsInTime();
    headsetLastTry();
    headsetHasNoAlternative();
    headsetUsesPeerChoice();
    headsetSwitchFails();
    headsetForcedStops();
    headsetRejectedTries();
    endWithRefusedRestore();
    fxWasDefaultAlready();
    damagedJournal();
    secondInstance();
    forcedStops();
    sessionEndAndOrder();
    engineOff();
    userChange();
    firstOutput();
    driverInstall();
    if (!bad) std::printf("PASS equalizer default output\n");
    return bad;
}
