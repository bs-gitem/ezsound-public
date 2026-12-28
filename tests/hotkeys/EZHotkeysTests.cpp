// SPDX-License-Identifier: AGPL-3.0-or-later
// and lane B12b, 2026-12-06.
#include "EZHotkeys.h"
#include "ListeningMute.h"

#include <cmath>
#include <crtdbg.h>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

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
    int removes = 0;
    bool failAllRemovals = false;
};

class FakeRegistrar final : public Registrar {
public:
    explicit FakeRegistrar(FakeState& state) : state(state) {}
    DWORD add(int id, KeyChord chord) noexcept override
    {
        ++state.adds;
        if (chord == state.external)
            return ERROR_HOTKEY_ALREADY_REGISTERED;
        if (chord.key == 'Y')
            return ERROR_ACCESS_DENIED;
        for (const auto& item : state.held)
            if (item.second == chord)
                return ERROR_HOTKEY_ALREADY_REGISTERED;
        state.held.emplace(id, chord);
        return ERROR_SUCCESS;
    }
    DWORD remove(int id) noexcept override
    {
        ++state.removes;
        if (state.failAllRemovals || state.failRemoval.count(id))
            return ERROR_ACCESS_DENIED;
        return state.held.erase(id) ? ERROR_SUCCESS : ERROR_HOTKEY_NOT_REGISTERED;
    }
private:
    FakeState& state;
};

struct Press {
    int count = 0;
    Action last = 0;
    DWORD thread = 0;
};
void pressed(void* context, Action action) noexcept
{
    auto& press = *static_cast<Press*>(context);
    ++press.count;
    press.last = action;
    press.thread = GetCurrentThreadId();
}

int idFor(const FakeState& fake, std::string_view text)
{
    const auto chord = parse(text);
    for (const auto& item : fake.held)
        if (chord && item.second == *chord)
            return item.first;
    return 0;
}

void testParser()
{
    const auto example = parse(" shift + cTrL + m\t");
    CHECK(example && example->modifiers == (MOD_CONTROL | MOD_SHIFT) && example->key == 'M');
    CHECK(example && format(*example) == "Ctrl+Shift+M");
    for (const auto input : {"Ctrl+Alt+A", "Ctrl+Shift+0", "Ctrl+Alt+Shift+F24", "Ctrl+Alt+F1", "Alt+Shift+F11", "Ctrl+Shift+F13"}) {
        const auto chord = parse(input);
        CHECK(chord && parse(format(*chord)) == chord);
    }
    for (const auto input : {"", "M", "Ctrl", "+M", "Ctrl+", "Ctrl++M", "Ctrl+CTRL+M",
                             "Ctrl+Alt", "M+Ctrl", "Ctrl+A+B", "Ctrl+Command+M", "Ctrl+Win+M",
                             "Shift+M", "Ctrl+Alt+F0", "Ctrl+Alt+F01", "Ctrl+Alt+F12", "Ctrl+Alt+F25",
                             "Ctrl+Alt+F2x", "Ctrl+Alt+F99999999999999999999999", "Ctrl+Alt+é"})
        CHECK(!parse(input));
    CHECK(format({MOD_CONTROL, VK_F12}).empty());
}

void testBindings()
{
    FakeState fake;
    Press press;
    {
        Hotkeys hotkeys(std::make_unique<FakeRegistrar>(fake), pressed, &press);
        CHECK(hotkeys.bind(1, "Ctrl+Shift+M"));
        const auto original = idFor(fake, "Ctrl+Shift+M");
        CHECK(original != 0);
        CHECK(hotkeys.bind(1, "shift+ctrl+m") && fake.adds == 1);
        CHECK(hotkeys.bind(1, "Ctrl+Shift").status == Status::invalidChord);
        auto clash = hotkeys.bind(1, "Ctrl+Shift+X");
        CHECK(clash.status == Status::clash && clash.nativeError == ERROR_HOTKEY_ALREADY_REGISTERED);
        CHECK(hotkeys.bind(2, "Ctrl+Shift+M").status == Status::clash);
        auto denied = hotkeys.bind(1, "Ctrl+Shift+Y");
        CHECK(denied.status == Status::win32Failure && denied.nativeError == ERROR_ACCESS_DENIED);
        CHECK(fake.held.size() == 1 && idFor(fake, "Ctrl+Shift+M") == original);
        CHECK(hotkeys.dispatch(original, {MOD_CONTROL | MOD_SHIFT, 'M'}));
        CHECK(press.last == 1 && press.count == 1 && press.thread == GetCurrentThreadId());

        const int adds = fake.adds;
        const int removes = fake.removes;
        Result crossBind;
        Result crossUnbind;
        Result crossClear;
        bool crossDispatch = true;
        std::thread worker([&] {
            crossBind = hotkeys.bind(2, "Ctrl+Shift+N");
            crossUnbind = hotkeys.unbind(1);
            crossClear = hotkeys.clear();
            crossDispatch = hotkeys.dispatch(original, {MOD_CONTROL | MOD_SHIFT, 'M'});
        });
        worker.join();
        CHECK(crossBind.status == Status::wrongThread && crossUnbind.status == Status::wrongThread);
        CHECK(crossClear.status == Status::wrongThread && !crossDispatch);
        CHECK(fake.adds == adds && fake.removes == removes && press.count == 1);

        fake.failRemoval.insert(original);
        CHECK(hotkeys.bind(1, "Ctrl+Shift+N").status == Status::win32Failure);
        CHECK(fake.held.size() == 1 && idFor(fake, "Ctrl+Shift+M") == original);
        CHECK(hotkeys.unbind(1).status == Status::win32Failure);
        fake.failRemoval.clear();
        CHECK(hotkeys.bind(1, "Ctrl+Shift+N"));
        const auto replacement = idFor(fake, "Ctrl+Shift+N");
        CHECK(replacement != 0 && replacement == original && fake.held.size() == 1);   // one id per action
        CHECK(!hotkeys.dispatch(original, {MOD_CONTROL | MOD_SHIFT, 'M'}));
        CHECK(!hotkeys.dispatch(replacement, {MOD_CONTROL | MOD_SHIFT, 'M'}));
        CHECK(hotkeys.dispatch(replacement, {MOD_CONTROL | MOD_SHIFT, 'N'}));
        CHECK(press.count == 2);
        CHECK(hotkeys.unbind(1) && hotkeys.unbind(1) && fake.held.empty());

        CHECK(hotkeys.bind(8, "Ctrl+Shift+B"));
        CHECK(hotkeys.bind(9, "Ctrl+Shift+C"));
        const auto first = idFor(fake, "Ctrl+Shift+B");
        fake.failRemoval.insert(first);
        CHECK(hotkeys.clear().status == Status::win32Failure);
        CHECK(fake.held.size() == 1 && fake.held.count(first));
        CHECK(!hotkeys.dispatch(first, {MOD_CONTROL | MOD_SHIFT, 'B'}));
        fake.failRemoval.clear();
        CHECK(hotkeys.clear() && fake.held.empty());
        CHECK(hotkeys.bind(3, "Ctrl+Shift+M"));
        fake.failAllRemovals = true;
        CHECK(hotkeys.bind(3, "Ctrl+Shift+N").status == Status::win32Failure);
        CHECK(fake.held.size() == 1 && idFor(fake, "Ctrl+Shift+N") == 0);   // nothing changed: the old chord stays live
        CHECK(hotkeys.dispatch(idFor(fake, "Ctrl+Shift+M"), {MOD_CONTROL | MOD_SHIFT, 'M'}));
        fake.failAllRemovals = false;
        CHECK(hotkeys.bind(4, "Ctrl+Shift+O"));
    }
    CHECK(fake.held.empty());
}


class FakeFocus final : public FocusSource {
public:
    FocusState state = FocusState::allowed;
    FocusState current() const noexcept override { return state; }
};

void testGameFocus()
{
    FakeState fake;
    FakeFocus focus;
    Press press;
    {
        GameSafeHotkeys hotkeys(std::make_unique<FakeRegistrar>(fake), focus, pressed, &press);
        constexpr KeyChord chord{MOD_CONTROL | MOD_SHIFT, 'M'};
        CHECK(hotkeys.bind(1, "Ctrl+Shift+M"));
        const auto first = idFor(fake, "Ctrl+Shift+M");
        CHECK(first != 0 && hotkeys.dispatch(first, chord));

        focus.state = FocusState::listedGame;
        // Deliver the old message before the foreground notification.
        CHECK(!hotkeys.dispatch(first, chord));
        CHECK(hotkeys.refreshFocus());
        CHECK(fake.held.empty() && press.count == 1);
        CHECK(statusMessage(hotkeys.status(1).status) == "Shortcuts are paused while a listed game has focus.");
        CHECK(hotkeys.bind(2, "Ctrl+Shift+B"));
        CHECK(hotkeys.bind(3, "Ctrl+Shift+B").status == Status::clash);
        CHECK(fake.held.empty());

        focus.state = FocusState::allowed;
        CHECK(hotkeys.refreshFocus());
        auto resumed = idFor(fake, "Ctrl+Shift+M");
        CHECK(resumed != 0 && resumed == first);   // pause and resume re-register the same id
        CHECK(hotkeys.dispatch(resumed, chord) && press.count == 2);

        focus.state = FocusState::unknown;
        fake.failRemoval.insert(resumed);
        CHECK(hotkeys.refreshFocus().status == Status::releaseFailed);
        CHECK(!hotkeys.dispatch(resumed, chord));
        CHECK(statusMessage(hotkeys.status(1).status) == "Windows could not release a shortcut.");
        focus.state = FocusState::allowed;
        CHECK(hotkeys.refreshFocus().status == Status::releaseFailed);
        CHECK(!hotkeys.dispatch(resumed, chord));

        fake.failRemoval.clear();
        fake.external = chord;
        CHECK(hotkeys.refreshFocus());
        CHECK(idFor(fake, "Ctrl+Shift+M") == 0 && hotkeys.status(1).status == Status::clash);
        CHECK(statusMessage(hotkeys.status(1).status) == "Shortcut already in use.");
        CHECK(idFor(fake, "Ctrl+Shift+B") != 0);
        fake.external = {MOD_CONTROL, 'X'};
        CHECK(hotkeys.bind(1, "Ctrl+Shift+M"));
        resumed = idFor(fake, "Ctrl+Shift+M");
        CHECK(hotkeys.dispatch(resumed, chord) && press.count == 3);
    }
    CHECK(fake.held.empty());

    focus.state = FocusState::listedGame;
    GameSafeHotkeys startInGame(std::make_unique<FakeRegistrar>(fake), focus, pressed, &press);
    CHECK(startInGame.bind(1, "Ctrl+Shift+M"));
    CHECK(startInGame.bind(2, "Ctrl+Shift+B"));
    CHECK(startInGame.unbind(2));
    CHECK(fake.held.empty());
    focus.state = FocusState::allowed;
    CHECK(startInGame.refreshFocus());
    CHECK(fake.held.size() == 1 && idFor(fake, "Ctrl+Shift+B") == 0);
}

struct FakeListenEngine {
    int calls = 0;
    bool muted = false;
    void setListeningMuted(bool on) noexcept
    {
        ++calls;
        muted = on;
    }
};

struct MuteFixture {
    bool model = false;
    FakeListenEngine engine;
    int redraws = 0;
    auto refresh() { return [this] { ++redraws; }; }
    void button(bool on) { ezsound::listening::setListeningMute(model, engine, on, refresh()); }
    static void shortcut(void* context, Action action) noexcept
    {
        auto& self = *static_cast<MuteFixture*>(context);
        if (action == 7)
            ezsound::listening::pressListeningMute(self.model, self.engine, self.refresh());
    }
};

void testListeningMute()
{
    FakeState fake;
    FakeFocus focus;
    MuteFixture fixture;
    GameSafeHotkeys hotkeys(std::make_unique<FakeRegistrar>(fake), focus, MuteFixture::shortcut, &fixture);
    CHECK(hotkeys.bind(7, "Ctrl+Shift+M"));
    const auto id = idFor(fake, "Ctrl+Shift+M");
    constexpr KeyChord chord{MOD_CONTROL | MOD_SHIFT, 'M'};
    CHECK(hotkeys.dispatch(id, chord));
    CHECK(fixture.model && fixture.redraws == 1);
    CHECK(fixture.engine.muted && fixture.engine.calls == 1);
    fixture.button(false);
    CHECK(!fixture.model && !fixture.engine.muted && fixture.engine.calls == 2);
    fixture.button(true);
    CHECK(hotkeys.dispatch(id, chord));
    CHECK(!fixture.model && fixture.redraws == 4);
    CHECK(!fixture.engine.muted && fixture.engine.calls == 4);
}

void testPersonalOutputGate()
{
    using namespace ezsound::listening;
    PersonalOutputMute output;
    float stereo[]{0.2f, -0.3f, 0.4f, -0.5f};
    CHECK(!output.silenceIfMuted(0, stereo, 2, 0) && stereo[0] == 0.2f);
    bool model = false;
    pressListeningMute(model, output, [] {});
    for (int bus = 1; bus != 6; ++bus)
        CHECK(!output.silenceIfMuted(bus, stereo, 2, 0) && stereo[3] == -0.5f);
    for (int lane : {0, 1}) {
        float fade[]{1.f, .25f, .5f, -.5f};
        CHECK(output.silenceIfMuted(0, fade, 2, lane));        // the first block fades
        float settled[]{1.f, .25f, .5f, -.5f};
        CHECK(output.silenceIfMuted(0, settled, 2, lane));     // later blocks are silent
        for (const auto sample : settled)
            CHECK(sample == 0.f);
    }
    setListeningMute(model, output, false, [] {});
    for (int lane : {0, 1}) {
        float rise[]{.2f, -.3f, .4f, -.5f};
        CHECK(output.silenceIfMuted(0, rise, 2, lane));        // unmute fades up
        float after[]{.2f, -.3f, .4f, -.5f};
        CHECK(!output.silenceIfMuted(0, after, 2, lane) && after[0] == .2f);
    }
}

template<class T, class = void> struct SilenceNeedsNoLane : std::false_type {};
template<class T> struct SilenceNeedsNoLane<T, std::void_t<decltype(std::declval<T&>().silenceIfMuted(0, static_cast<float*>(nullptr), std::size_t{0}))>> : std::true_type {};
// B12c item 1: a caller without a lane does not compile.
static_assert(!SilenceNeedsNoLane<ezsound::listening::PersonalOutputMute>::value, "silenceIfMuted needs an explicit lane");

// Fix 2: only chords with Ctrl+Alt, Ctrl+Shift or Alt+Shift are accepted.
void testChordRules()
{
    for (const auto text : {"Ctrl+C", "Ctrl+V", "Ctrl+W", "Alt+F4", "Alt+A", "Ctrl+F1", "Shift+Q", "Alt+Tab"})
        CHECK(!parse(text));
    for (const auto text : {"Ctrl+Alt+M", "Ctrl+Shift+M", "Alt+Shift+M", "Ctrl+Alt+Shift+F24"})
        CHECK(parse(text));
    CHECK(!valid({MOD_CONTROL, 'C'}) && !valid({MOD_ALT, VK_F4}) && !valid({MOD_SHIFT, 'A'}));
    CHECK(valid({MOD_CONTROL | MOD_ALT, 'M'}) && valid({MOD_ALT | MOD_SHIFT, 'M'}));

    FakeState fake;
    FakeFocus focus;
    GameSafeHotkeys hotkeys(std::make_unique<FakeRegistrar>(fake), focus, pressed, nullptr);
    CHECK(hotkeys.bind(1, "Ctrl+C").status == Status::invalidChord);
    CHECK(hotkeys.bind(1, KeyChord{MOD_ALT, VK_F4}).status == Status::invalidChord);
    CHECK(fake.held.empty() && fake.adds == 0);
    CHECK(hotkeys.bind(1, "Ctrl+Alt+M") && fake.held.size() == 1);
}

// Fix 3: one Windows id per action. Many pause and resume cycles never run the id range out.
void testStableIds()
{
    FakeState fake;
    FakeFocus focus;
    Press press;
    GameSafeHotkeys hotkeys(std::make_unique<FakeRegistrar>(fake), focus, pressed, &press);
    constexpr int rows = 15;
    std::vector<std::string> text;
    std::vector<int> ids;
    for (int row = 0; row < rows; ++row) {
        text.push_back(std::string("Ctrl+Alt+") + static_cast<char>('A' + row));
        CHECK(hotkeys.bind(row + 1, text.back()));
        ids.push_back(idFor(fake, text.back()));
    }
    bool everyCycleWorked = true;
    for (int cycle = 0; cycle < 10000; ++cycle) {
        focus.state = FocusState::listedGame;
        everyCycleWorked = hotkeys.refreshFocus() && fake.held.empty() && everyCycleWorked;
        focus.state = FocusState::allowed;
        everyCycleWorked = hotkeys.refreshFocus() && fake.held.size() == rows && everyCycleWorked;
    }
    CHECK(everyCycleWorked);
    bool allRegistered = true, allSameId = true;
    for (int row = 0; row < rows; ++row) {
        const auto result = hotkeys.status(row + 1);
        allRegistered = result.status == Status::ok && allRegistered;
        allSameId = idFor(fake, text[row]) == ids[row] && allSameId;
    }
    CHECK(allRegistered && allSameId);
    CHECK(hotkeys.bind(rows + 1, "Ctrl+Shift+Q"));   // a new action still gets an id
    // A stale message for an id with no live binding is dropped.
    CHECK(hotkeys.unbind(1) && !hotkeys.dispatch(ids[0], {MOD_CONTROL | MOD_ALT, 'A'}));
}

struct FakeProbe final : ProcessProbe {
    ForegroundProcess front;
    ForegroundProcess hosted;
    ForegroundProcess foreground() const override { return front; }
    ForegroundProcess hostedApp() const override { return hosted; }
};
ForegroundProcess exe(const wchar_t* name) { return {ForegroundProcess::Kind::exe, name}; }
ForegroundProcess unreadable() { return {ForegroundProcess::Kind::unreadable, {}}; }

// Fix 1 and fix 7: what the Windows adapter decides from the foreground process.
void testFocusSource()
{
    FakeProbe probe;
    Win32FocusSource source(probe);
    CHECK(source.current() == FocusState::allowed);   // no games listed: nothing to pause for
    probe.front = unreadable();
    CHECK(source.current() == FocusState::allowed);
    source.setGames({L"Game-Win64-Shipping.exe"});

    probe.front = exe(L"notepad.exe");
    CHECK(source.current() == FocusState::allowed);
    probe.front = exe(L"GAME-win64-shipping.EXE");
    CHECK(source.current() == FocusState::listedGame);
    probe.front = exe(L"Game-Win64-Shipping.exe.bak");
    CHECK(source.current() == FocusState::allowed);
    probe.front = exe(L"mygame-Win64-Shipping.exe");
    CHECK(source.current() == FocusState::allowed);
    probe.front = unreadable();                         // a protected anti-cheat game: pause
    CHECK(source.current() == FocusState::unknown);
    probe.front = {};                                   // no foreground window: keep the last state
    CHECK(source.current() == FocusState::noWindow);

    // Store (UWP) game: the foreground exe is the frame host. Look at the hosted app.
    probe.front = exe(L"ApplicationFrameHost.exe");
    probe.hosted = exe(L"game-win64-shipping.exe");
    CHECK(source.current() == FocusState::listedGame);
    probe.front = exe(L"applicationframehost.exe");
    CHECK(source.current() == FocusState::listedGame);
    probe.hosted = exe(L"Calculator.exe");
    CHECK(source.current() == FocusState::allowed);
    probe.hosted = {};                                  // nothing hosted found: the frame host is not a game
    CHECK(source.current() == FocusState::allowed);
    probe.hosted = unreadable();
    CHECK(source.current() == FocusState::unknown);
}

// Fix 1: unreadable pauses, a null foreground window keeps the last state (no flapping on a desktop switch).
void testFocusUnknownAndNoWindow()
{
    FakeState fake;
    FakeProbe probe;
    Win32FocusSource source(probe);
    source.setGames({L"Game.exe"});
    Press press;
    GameSafeHotkeys hotkeys(std::make_unique<FakeRegistrar>(fake), source, pressed, &press);
    CHECK(hotkeys.bind(1, "Ctrl+Alt+M"));
    const auto id = idFor(fake, "Ctrl+Alt+M");

    probe.front = exe(L"notepad.exe");
    CHECK(hotkeys.refreshFocus() && fake.held.size() == 1);
    probe.front = {};                                   // desktop switch while allowed: stay registered
    CHECK(hotkeys.refreshFocus() && fake.held.size() == 1);
    CHECK(hotkeys.dispatch(id, {MOD_CONTROL | MOD_ALT, 'M'}) && press.count == 1);

    probe.front = unreadable();                         // cannot read the process: pause
    CHECK(hotkeys.refreshFocus() && fake.held.empty());
    CHECK(hotkeys.status(1).status == Status::focusUnknown);
    probe.front = {};                                   // desktop switch while paused: stay paused
    CHECK(hotkeys.refreshFocus() && fake.held.empty());
    CHECK(hotkeys.status(1).status == Status::focusUnknown);
    CHECK(!hotkeys.dispatch(id, {MOD_CONTROL | MOD_ALT, 'M'}) && press.count == 1);

    probe.front = exe(L"notepad.exe");                  // a readable app again: resume
    CHECK(hotkeys.refreshFocus() && fake.held.size() == 1);
    probe.front = exe(L"Game.exe");
    CHECK(hotkeys.refreshFocus() && fake.held.empty());
    probe.front = {};
    CHECK(hotkeys.refreshFocus() && fake.held.empty());
    CHECK(hotkeys.status(1).status == Status::pausedForGame);
}

// Fix 5: a change of mute state fades over one block. The first muted block falls to zero, later blocks are zero.
void testMuteFade()
{
    using ezsound::listening::PersonalOutputMute;
    constexpr std::size_t frames = 64;
    const auto fill = [](float* block) {
        for (std::size_t i = 0; i < frames; ++i) { block[i * 2] = .5f; block[i * 2 + 1] = -.25f; }
    };
    PersonalOutputMute gate;
    float block[frames * 2];
    fill(block);
    CHECK(!gate.silenceIfMuted(0, block, frames, 0) && block[0] == .5f);   // unmuted: untouched

    gate.setListeningMuted(true);
    CHECK(gate.silenceIfMuted(0, block, frames, 0));
    bool smooth = true;
    for (std::size_t i = 0; i < frames; ++i) {
        const float gain = 1.f - static_cast<float>(i + 1) / static_cast<float>(frames);
        smooth = std::abs(block[i * 2] - .5f * gain) < 1e-6f && std::abs(block[i * 2 + 1] + .25f * gain) < 1e-6f && smooth;
        if (i > 0)
            smooth = block[i * 2] < block[(i - 1) * 2] && smooth;
    }
    CHECK(smooth);
    CHECK(block[0] > .4f);                                              // no hard cut at the start of the block
    CHECK(block[(frames - 1) * 2] == 0.f && block[(frames - 1) * 2 + 1] == 0.f);
    fill(block);
    CHECK(gate.silenceIfMuted(0, block, frames, 0));
    bool silent = true;
    for (const auto sample : block)
        silent = sample == 0.f && silent;
    CHECK(silent);

    gate.setListeningMuted(false);                                      // unmute fades up the same way
    fill(block);
    CHECK(gate.silenceIfMuted(0, block, frames, 0));
    CHECK(block[0] < .01f && block[(frames - 1) * 2] == .5f);
    fill(block);
    CHECK(!gate.silenceIfMuted(0, block, frames, 0) && block[0] == .5f);

    // Personal B has its own fade level and other buses are never touched.
    gate.setListeningMuted(true);
    fill(block);
    CHECK(gate.silenceIfMuted(0, block, frames, 0));
    fill(block);
    CHECK(gate.silenceIfMuted(0, block, frames, 1) && block[0] > .4f && block[(frames - 1) * 2] == 0.f);
    fill(block);
    CHECK(!gate.silenceIfMuted(1, block, frames, 1) && block[0] == .5f);
}

// Fix 9: the foreground hook finds its owner by hook handle. Two owners on one thread each keep their entry.
void testHookRegistry()
{
    detail::HookRegistry<int> registry;
    int first = 1, second = 2;
    const auto hookA = reinterpret_cast<HWINEVENTHOOK>(static_cast<std::uintptr_t>(0x10));
    const auto hookB = reinterpret_cast<HWINEVENTHOOK>(static_cast<std::uintptr_t>(0x20));
    registry.add(hookA, &first);
    registry.add(hookB, &second);
    CHECK(registry.find(hookA) == &first && registry.find(hookB) == &second);
    registry.remove(hookA);
    CHECK(registry.find(hookA) == nullptr && registry.find(hookB) == &second);
    CHECK(registry.find(reinterpret_cast<HWINEVENTHOOK>(static_cast<std::uintptr_t>(0x30))) == nullptr);
}

// Fix 9, real hooks (--hooks): two services on one thread both get a working foreground hook. No hotkey is registered.
void testRealHooks()
{
    FakeFocus focus;
    Press press;
    GameSafeHotkeys first(focus, pressed, &press);
    GameSafeHotkeys second(focus, pressed, &press);
    CHECK(first.refreshFocus());
    CHECK(second.refreshFocus());
    CHECK(second.status(1).status == Status::notBound);   // not focusMonitorFailed
    if (failures == 0)
        std::puts("Hook smoke: two services each got a foreground hook");
}

void testWin32()
{
    Press press;
    Hotkeys hotkeys(pressed, &press);
    const auto result = hotkeys.bind(1, "Ctrl+Alt+Shift+F24");
    if (!result)
        std::fprintf(stderr, "Win32 smoke registration error: %lu\n", result.nativeError);
    CHECK(result);
    if (result) {
        const auto removal = hotkeys.unbind(1);
        if (!removal)
            std::fprintf(stderr, "Win32 smoke unregistration error: %lu\n", removal.nativeError);
        CHECK(removal);
    }
    CHECK(press.count == 0);
    if (failures == 0)
        std::puts("Win32 smoke: registered and explicitly released Ctrl+Alt+Shift+F24");
}
}

int main(int argc, char** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    for (int category : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(category, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(category, _CRTDBG_FILE_STDERR);
    }

    if (argc == 1) {
        testParser();
        testBindings();
        testGameFocus();
        testListeningMute();
        testPersonalOutputGate();
        testChordRules();
        testStableIds();
        testFocusSource();
        testFocusUnknownAndNoWindow();
        testMuteFade();
        testHookRegistry();
    } else if (argc == 2 && std::string_view(argv[1]) == "--hooks") {
        testRealHooks();
    } else if (argc == 2 && std::string_view(argv[1]) == "--win32") {
        testWin32();
    } else {
        return 2;
    }
    if (failures == 0)
        std::puts("PASS");
    return failures == 0 ? 0 : 1;
}
