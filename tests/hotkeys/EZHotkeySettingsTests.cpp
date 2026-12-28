// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline checks for HotkeySettings. Fake registrations only: no real global hotkey is registered.
// Fake save function only: no real settings file is read or written.
#include "EZHotkeySettings.h"

#include <crtdbg.h>
#include <cstdio>
#include <set>
#include <type_traits>
#include <utility>

namespace ezsound::hotkeys {
// The only way tests reach HotkeySettings internals (the class names this struct as its friend).
struct HotkeySettingsTestAccess {
    // Deliver one press as the OS would, with the registration id and chord.
    static bool deliver(HotkeySettings& settings, int osId, KeyChord chord) noexcept
    {
        return settings.service && settings.service->dispatch(osId, chord);
    }
};
}

using namespace ezsound::hotkeys;

namespace {
int failures = 0;
void check(bool passed, const char* expression, int line)
{
    if (!passed) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        ++failures;
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

struct FakeState {
    std::map<int, KeyChord> held;
    std::set<int> failRemoval;
    KeyChord external{MOD_CONTROL | MOD_SHIFT, 'X'};
    int adds = 0;
};

class FakeRegistrar final : public Registrar {
public:
    explicit FakeRegistrar(FakeState& state) : state(state) {}
    DWORD add(int id, KeyChord chord) noexcept override
    {
        ++state.adds;
        if (chord == state.external)
            return ERROR_HOTKEY_ALREADY_REGISTERED;
        for (const auto& item : state.held)
            if (item.second == chord)
                return ERROR_HOTKEY_ALREADY_REGISTERED;
        state.held.emplace(id, chord);
        return ERROR_SUCCESS;
    }
    DWORD remove(int id) noexcept override
    {
        if (state.failRemoval.count(id))
            return ERROR_ACCESS_DENIED;
        return state.held.erase(id) ? ERROR_SUCCESS : ERROR_HOTKEY_NOT_REGISTERED;
    }
private:
    FakeState& state;
};

class FakeFocus final : public FocusSource {
public:
    FocusState state = FocusState::allowed;
    FocusState current() const noexcept override { return state; }
};

struct Fixture {
    FakeState fake;
    FakeFocus focus;
    Persisted disk;            // what the fake settings file holds
    bool failSave = false;
    int saves = 0;
    std::vector<std::string> pressed;
    std::wstring lease = L"Local\\EZSoundHotkeyTest" + std::to_wstring(GetCurrentProcessId());

    std::unique_ptr<HotkeySettings> make(Persisted initial, const wchar_t* leaseName = nullptr)
    {
        disk = initial;
        return std::make_unique<HotkeySettings>(
            std::move(initial),
            [this](const Persisted& next) { ++saves; if (failSave) return false; disk = next; return true; },
            [this](const std::string& id) { pressed.push_back(id); },
            &focus,
            [this] { return std::make_unique<FakeRegistrar>(fake); },
            leaseName ? leaseName : lease.c_str());
    }
};

int idFor(const FakeState& fake, std::string_view text)
{
    const auto chord = parse(text);
    for (const auto& item : fake.held)
        if (chord && item.second == *chord)
            return item.first;
    return 0;
}

void testStartAndStatus()
{
    Fixture f;
    Persisted p;
    p.chords["mute:listening"] = "Ctrl+Alt+F13";
    p.chords["listening:ab"] = "Ctrl+Alt+F14";
    p.chords["profile:live:Stream"] = "not a chord";   // unresolved: kept, visible, inactive
    p.chords["dsp:onoff"] = "Ctrl+Shift+X";            // owned by another program
    p.version = currentSettingsVersion;
    auto s = f.make(p);
    CHECK(s->start());
    CHECK(f.fake.held.size() == 2);
    CHECK(s->status("mute:listening"));
    CHECK(s->status("profile:live:Stream").status == Status::invalidChord);
    CHECK(s->chordText("profile:live:Stream") == "not a chord");
    CHECK(s->status("dsp:onoff").status == Status::clash);
    CHECK(s->statusText("dsp:onoff") == "Shortcut already in use.");
    CHECK(s->status("dsp:nextpreset").status == Status::notBound);

    // Press path: id -> stable action id string.
    const int id = idFor(f.fake, "Ctrl+Alt+F13");
    CHECK(id != 0 && HotkeySettingsTestAccess::deliver(*s, id, {MOD_CONTROL | MOD_ALT, VK_F13}));
    CHECK(f.pressed.size() == 1 && f.pressed[0] == "mute:listening");
    CHECK(!HotkeySettingsTestAccess::deliver(*s, id + 100, {MOD_CONTROL | MOD_ALT, VK_F13}) && f.pressed.size() == 1);
    // A queued press from before a listed game took focus never runs.
    f.focus.state = FocusState::listedGame;
    CHECK(!HotkeySettingsTestAccess::deliver(*s, id, {MOD_CONTROL | MOD_ALT, VK_F13}) && f.pressed.size() == 1);
    f.focus.state = FocusState::allowed;
    CHECK(s->refresh());

    // The clash clears when the other owner lets go. Retry registers it.
    f.fake.external = {MOD_CONTROL, 'Q'};
    CHECK(s->retry());
    CHECK(s->status("dsp:onoff"));
    CHECK(f.fake.held.size() == 3);
}

void testAssignTransaction()
{
    Fixture f;
    Persisted p;
    p.version = currentSettingsVersion;
    auto s = f.make(p);
    CHECK(s->start());
    CHECK(s->assign("mute:listening", "Ctrl+Alt+F13"));
    CHECK(f.disk.chords["mute:listening"] == "Ctrl+Alt+F13" && f.saves == 1);
    // A clash with the system never reaches the settings file.
    const int savesBefore = f.saves;
    CHECK(s->assign("listening:ab", "Ctrl+Shift+X").status == Status::clash);
    CHECK(f.saves == savesBefore && !f.disk.chords.count("listening:ab"));
    // Another EZ Sound action owns the chord.
    CHECK(s->assign("listening:ab", "Ctrl+Alt+F13").status == Status::clash);
    CHECK(s->assign("listening:ab", "Ctrl+Alt").status == Status::invalidChord);

    // A failed write restores the prior registration and the prior text.
    f.failSave = true;
    const auto before = idFor(f.fake, "Ctrl+Alt+F13");
    CHECK(s->assign("mute:listening", "Ctrl+Alt+F15").status == Status::saveFailed);
    CHECK(s->chordText("mute:listening") == "Ctrl+Alt+F13");
    CHECK(idFor(f.fake, "Ctrl+Alt+F15") == 0 && idFor(f.fake, "Ctrl+Alt+F13") != 0);
    (void)before;
    CHECK(s->status("mute:listening"));
    f.failSave = false;

    // A failed write on a brand new binding leaves nothing registered.
    f.failSave = true;
    CHECK(s->assign("listening:ab", "Ctrl+Alt+F16").status == Status::saveFailed);
    CHECK(idFor(f.fake, "Ctrl+Alt+F16") == 0 && s->status("listening:ab").status == Status::notBound);
    f.failSave = false;

    CHECK(s->clear("mute:listening"));
    CHECK(!f.disk.chords.count("mute:listening") && f.fake.held.empty());
}

void testGamePauseAndList()
{
    Fixture f;
    Persisted p;
    p.chords["mute:listening"] = "Ctrl+Alt+F13";
    p.version = currentSettingsVersion;
    auto s = f.make(p);
    CHECK(s->start() && f.fake.held.size() == 1);

    f.focus.state = FocusState::listedGame;
    CHECK(s->refresh());
    CHECK(f.fake.held.empty());
    CHECK(s->status("mute:listening").status == Status::pausedForGame);
    // An assignment made during the pause is saved and stays inactive.
    CHECK(s->assign("listening:ab", "Ctrl+Alt+F14"));
    CHECK(f.fake.held.empty() && f.disk.chords["listening:ab"] == "Ctrl+Alt+F14");
    f.focus.state = FocusState::allowed;
    CHECK(s->refresh() && f.fake.held.size() == 2);

    CHECK(!s->setGames({L"C:\\Games\\a.exe"}).ok);
    CHECK(!s->setGames({L"notanexe"}).ok);
    CHECK(!s->setGames({L"*.exe"}).ok);
    CHECK(f.disk.games.empty());
    const auto good = s->setGames({L" Game-Win64-Shipping.exe ", L"game-win64-shipping.EXE", L"Other.exe"});
    CHECK(good.ok && f.disk.games.size() == 2 && f.disk.games[0] == L"Game-Win64-Shipping.exe");
}

void testOffAndLease()
{
    Fixture f;
    Persisted p;
    p.chords["mute:listening"] = "Ctrl+Alt+F13";
    p.version = currentSettingsVersion;
    auto first = f.make(p);
    CHECK(first->start() && first->ownsShortcuts());

    // The second GUI host does not get the lease and registers nothing.
    Fixture g;
    auto second = g.make(p, f.lease.c_str());
    CHECK(second->start().status == Status::notOwner);
    CHECK(g.fake.held.empty() && !second->ownsShortcuts());
    CHECK(second->status("mute:listening").status == Status::notOwner);

    // Off: the registrations are gone before Off is reported, then the lease is free.
    CHECK(first->setEnabled(false).status == Status::off);
    CHECK(f.fake.held.empty() && !first->ownsShortcuts() && !f.disk.enabled);
    CHECK(first->status("mute:listening").status == Status::off);
    CHECK(second->start().status == Status::notOwner || second->start());
    CHECK(second->ownsShortcuts() && g.fake.held.size() == 1);
    CHECK(second->setEnabled(false).status == Status::off);

    // On again from the first host.
    CHECK(first->setEnabled(true));
    CHECK(f.fake.held.size() == 1 && f.disk.enabled);

    // A failed write leaves the switch alone.
    f.failSave = true;
    CHECK(first->setEnabled(false).status == Status::saveFailed);
    CHECK(first->enabled() && f.fake.held.size() == 1);
}

template<class T, class = void> struct HasDeliverForTest : std::false_type {};
template<class T> struct HasDeliverForTest<T, std::void_t<decltype(std::declval<T&>().deliverForTest(0, KeyChord{}))>> : std::true_type {};
template<class T, class = void> struct ImportNeedsNoSupport : std::false_type {};
template<class T> struct ImportNeedsNoSupport<T, std::void_t<decltype(std::declval<T&>().importLegacy(std::declval<const std::map<std::string, int>&>(), true))>> : std::true_type {};
// B12c item 2: importLegacy needs the `supported` argument.
static_assert(!ImportNeedsNoSupport<HotkeySettings>::value, "importLegacy needs an explicit supported flag");
// Fix 9a: the press seam is not part of the production interface.
static_assert(!HasDeliverForTest<HotkeySettings>::value, "deliverForTest must stay test-only");

// Fix 9b: the lease keeps its own copy of the name, so a temporary name string may die.
void testLeaseOwnsName()
{
    const std::wstring shared = L"Local\\EZSoundLeaseNameTest" + std::to_wstring(GetCurrentProcessId());
    auto first = std::make_unique<OwnerLease>(std::wstring(shared));   // a temporary string
    CHECK(first->acquire() && first->held());
    OwnerLease other(shared);
    CHECK(!other.acquire());           // same name: the first lease really holds it
    first->release();
    CHECK(other.acquire());
}

// Fix 6: the user's old On/Off choice is saved. Whether this PC supports shortcuts is never saved.
void testLegacySupportKeptApart()
{
    const std::map<std::string, int> packed{{"dsp:onoff", (6 << 16) | 'Q'}};
    Fixture f;
    auto first = f.make(Persisted{});
    CHECK(first->importLegacy(packed, true, false));     // first launch, no support
    CHECK(f.disk.enabled && f.disk.version == currentSettingsVersion);
    CHECK(first->start().status == Status::win32Failure && f.fake.held.empty());
    CHECK(first->status("dsp:onoff").status == Status::win32Failure);

    Fixture g;                                           // a later launch, same file, now supported
    auto later = g.make(f.disk);
    CHECK(later->importLegacy(packed, false, true));     // import is done: this choice is ignored
    CHECK(later->start() && g.fake.held.size() == 1);

    Fixture h;                                           // the user's own Off choice is still saved
    auto chosenOff = h.make(Persisted{});
    CHECK(chosenOff->importLegacy(packed, false, true) && !h.disk.enabled);
}

void testLegacyImport()
{
    Fixture f;
    Persisted p;
    p.chords["dsp:onoff"] = "Ctrl+Alt+F20";    // an existing mixer assignment wins
    auto s = f.make(p);
    const std::map<std::string, int> packed{
        {"dsp:onoff", (6 << 16) | 'Q'}, {"dsp:openclose", (6 << 16) | 'E'},
        {"dsp:nextpreset", 0}, {"dsp:previouspreset", (4 << 16) | 'A' /* Shift only: not allowed */},
    };
    CHECK(s->importLegacy(packed, true, true));
    CHECK(f.disk.chords["dsp:onoff"] == "Ctrl+Alt+F20");
    CHECK(f.disk.chords["dsp:openclose"] == "Ctrl+Shift+E");
    CHECK(!f.disk.chords.count("dsp:nextpreset") && !f.disk.chords.count("dsp:previouspreset"));
    CHECK(f.disk.version == currentSettingsVersion);
    const int saves = f.saves;
    CHECK(s->importLegacy(packed, false, true) && f.saves == saves);   // once only
    CHECK(f.disk.enabled);

    Fixture g;
    auto off = g.make(Persisted{});
    CHECK(off->importLegacy(packed, false, true) && !g.disk.enabled);
    CHECK(off->start().status == Status::off && g.fake.held.empty());
}
}

int main()
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    testStartAndStatus();
    testAssignTransaction();
    testGamePauseAndList();
    testOffAndLease();
    testLegacyImport();
    testLegacySupportKeptApart();
    testLeaseOwnsName();
    if (failures == 0)
        std::puts("PASS");
    return failures == 0 ? 0 : 1;
}
