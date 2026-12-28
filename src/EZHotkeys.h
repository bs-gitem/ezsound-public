// SPDX-License-Identifier: AGPL-3.0-or-later
// 2026-12-06.
#pragma once

#include <charconv>
#include <cstdint>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace ezsound::hotkeys {

struct KeyChord {
    UINT modifiers;
    UINT key;

    friend bool operator==(KeyChord a, KeyChord b) noexcept
    {
        return a.modifiers == b.modifiers && a.key == b.key;
    }
};

inline constexpr UINT supportedModifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT;
// RegisterHotKey ids for this app stay inside the range Windows gives to applications.
inline constexpr int maxHotkeyId = 0xBFFF;

// A global shortcut needs two modifiers (Ctrl+Alt, Ctrl+Shift or Alt+Shift, extra ones allowed).
// One modifier alone would steal Ctrl+C, Ctrl+V, Alt+F4 and similar keys from every program.
inline bool hasChordModifiers(UINT modifiers) noexcept
{
    constexpr UINT pairs[] = {MOD_CONTROL | MOD_ALT, MOD_CONTROL | MOD_SHIFT, MOD_ALT | MOD_SHIFT};
    for (const UINT pair : pairs)
        if ((modifiers & pair) == pair)
            return true;
    return false;
}

inline bool valid(KeyChord chord) noexcept
{
    const auto key = chord.key;
    const bool supportedKey = (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')
        || (key >= VK_F1 && key <= VK_F24 && key != VK_F12);
    return supportedKey && (chord.modifiers & ~supportedModifiers) == 0 && hasChordModifiers(chord.modifiers);
}

inline std::optional<KeyChord> parse(std::string_view text)
{
    KeyChord chord{};
    for (;;) {
        const auto separator = text.find('+');
        auto part = text.substr(0, separator);
        const auto first = part.find_first_not_of(" \t");
        if (first == std::string_view::npos)
            return std::nullopt;
        part = part.substr(first, part.find_last_not_of(" \t") - first + 1);
        if (part.size() > 5)
            return std::nullopt;
        std::string token(part);
        for (auto& c : token)
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');

        if (separator == std::string_view::npos) {
            if (token.size() == 1) {
                chord.key = static_cast<unsigned char>(token.front());
            } else if (token.front() == 'F' && token[1] >= '1' && token[1] <= '9') {
                int number = 0;
                const auto end = token.data() + token.size();
                const auto converted = std::from_chars(token.data() + 1, end, number);
                if (converted.ec == std::errc{} && converted.ptr == end && number <= 24)
                    chord.key = VK_F1 + static_cast<UINT>(number - 1);
            }
            if (valid(chord))
                return chord;
            return std::nullopt;
        }

        UINT flag = 0;
        if (token == "CTRL")
            flag = MOD_CONTROL;
        else if (token == "ALT")
            flag = MOD_ALT;
        else if (token == "SHIFT")
            flag = MOD_SHIFT;
        if (flag == 0 || (chord.modifiers & flag) != 0)
            return std::nullopt;
        chord.modifiers |= flag;
        text.remove_prefix(separator + 1);
    }
}

inline std::string format(KeyChord chord)
{
    if (!valid(chord))
        return {};
    std::string text;
    if (chord.modifiers & MOD_CONTROL)
        text += "Ctrl+";
    if (chord.modifiers & MOD_ALT)
        text += "Alt+";
    if (chord.modifiers & MOD_SHIFT)
        text += "Shift+";
    if (chord.key >= VK_F1 && chord.key <= VK_F24)
        return text + "F" + std::to_string(chord.key - VK_F1 + 1);
    return text + static_cast<char>(chord.key);
}

enum class Status { ok, invalidChord, clash, wrongThread, win32Failure, idsExhausted, pausedForGame, focusUnknown, releaseFailed, focusMonitorFailed, notBound, saveFailed, notOwner, off };

struct Result {
    Status status = Status::ok;
    DWORD nativeError = ERROR_SUCCESS;

    explicit operator bool() const noexcept { return status == Status::ok; }
};

// The service owns its registrar. Return ERROR_SUCCESS or a Win32 error code.
class Registrar {
public:
    virtual ~Registrar() = default;
    virtual DWORD add(int id, KeyChord chord) noexcept = 0;
    virtual DWORD remove(int id) noexcept = 0;
};

namespace detail {

class WindowRegistrar final : public Registrar {
public:
    using Deliver = void (*)(void*, int, KeyChord) noexcept;

    WindowRegistrar(Deliver deliver, void* context)
        : deliver(deliver), context(context),
          className(L"EZSound.GlobalHotkeys." + std::to_wstring(reinterpret_cast<std::uintptr_t>(this)))
    {
        WNDCLASSW windowClass{};
        windowClass.hInstance = instance;
        windowClass.lpfnWndProc = windowProc;
        windowClass.lpszClassName = className.c_str();
        atom = RegisterClassW(&windowClass);
        if (atom != 0) {
            window = CreateWindowExW(0, className.c_str(), L"", 0, 0, 0, 0, 0,
                                     HWND_MESSAGE, nullptr, instance, this);
        }
        if (!window)
            startupError = lastError();
    }

    ~WindowRegistrar() override
    {
        if (window)
            DestroyWindow(window);
        if (atom)
            UnregisterClassW(className.c_str(), instance);
    }

    DWORD add(int id, KeyChord chord) noexcept override
    {
        if (!window)
            return startupError;
        if (!RegisterHotKey(window, id, chord.modifiers | MOD_NOREPEAT, chord.key))
            return lastError();
        return ERROR_SUCCESS;
    }

    DWORD remove(int id) noexcept override
    {
        if (!window)
            return startupError;
        if (!UnregisterHotKey(window, id))
            return lastError();
        return ERROR_SUCCESS;
    }

private:
    static DWORD lastError() noexcept
    {
        const auto error = GetLastError();
        return error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM id, LPARAM data) noexcept
    {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(data);
            SetLastError(ERROR_SUCCESS);
            if (SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams)) == 0
                && GetLastError() != ERROR_SUCCESS)
                return FALSE;
        }
        if (message == WM_HOTKEY && id > 0 && id <= maxHotkeyId) {
            auto* self = reinterpret_cast<WindowRegistrar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
            if (self) {
                self->deliver(self->context, static_cast<int>(id),
                              {LOWORD(data) & supportedModifiers, HIWORD(data)});
                return 0;
            }
        }
        return DefWindowProcW(window, message, id, data);
    }

    Deliver deliver;
    void* context;
    std::wstring className;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    ATOM atom = 0;
    HWND window = nullptr;
    DWORD startupError = ERROR_SUCCESS;
};

} // namespace detail

using Action = int;

// Create and destroy on the message thread. Calls from another thread are rejected.
// The callback runs synchronously on that same thread. Keep its context alive through destruction.
//
// Every action keeps ONE Windows id for the life of this object. A pause and resume (or a new chord) unregisters
// and registers that same id, so the id range cannot run out. A press that was queued before a release is stopped
// by the press guard (focus is checked on every press) and by the active-binding and chord checks in dispatch().
class Hotkeys final {
public:
    using Callback = void (*)(void*, Action) noexcept;

    using PressGuard = bool (*)(void*) noexcept;

    explicit Hotkeys(Callback callback, void* context = nullptr,
                     PressGuard guard = nullptr, void* guardContext = nullptr)
        : Hotkeys(std::make_unique<detail::WindowRegistrar>(forwardPress, this), callback, context, guard, guardContext)
    {
    }

    Hotkeys(std::unique_ptr<Registrar> registrar, Callback callback, void* context = nullptr,
            PressGuard guard = nullptr, void* guardContext = nullptr)
        : registrar(std::move(registrar)), callback(callback), context(context), guard(guard), guardContext(guardContext)
    {
    }

    Hotkeys(const Hotkeys&) = delete;
    Hotkeys& operator=(const Hotkeys&) = delete;

    ~Hotkeys()
    {
        if (!isOwnerThread())
            std::terminate();
        clear();
        registrar.reset();
    }

    Result bind(Action action, std::string_view text)
    {
        if (!isOwnerThread())
            return {Status::wrongThread};
        const auto chord = parse(text);
        if (!chord)
            return {Status::invalidChord};

        return bind(action, *chord);
    }

    Result bind(Action action, KeyChord chord)
    {
        if (!isOwnerThread())
            return {Status::wrongThread};
        if (!valid(chord))
            return {Status::invalidChord};
        const auto id = osIdFor(action);
        if (!id)
            return {Status::idsExhausted};
        auto slot = bindings.find(*id);
        if (slot != bindings.end() && slot->second.active && slot->second.chord == chord)
            return {};

        // Free the id first (an old chord, or a release that failed earlier), then register the new chord on it.
        // If the release fails nothing changes. If the new chord is refused, the old chord goes back.
        std::optional<KeyChord> previous;
        if (slot != bindings.end()) {
            if (slot->second.active)
                previous = slot->second.chord;
            slot->second.active = false;
            const auto released = remove(slot);
            if (!released) {
                slot->second.active = previous.has_value();
                return released;
            }
        }
        const auto result = place(*id, action, chord);
        if (!result && previous)
            place(*id, action, *previous);
        return result;
    }

    Result unbind(Action action) noexcept
    {
        if (!isOwnerThread())
            return {Status::wrongThread};
        const auto id = osIds.find(action);
        if (id == osIds.end())
            return {};
        const auto slot = bindings.find(id->second);
        if (slot != bindings.end() && slot->second.active)
            return remove(slot);
        return {};
    }

    // True while the action's chord is registered and live.
    bool bound(Action action) const noexcept
    {
        const auto id = osIds.find(action);
        if (id == osIds.end())
            return false;
        const auto slot = bindings.find(id->second);
        return slot != bindings.end() && slot->second.active;
    }

    // Disable dispatch first, then attempt every release. Failed releases can be retried.
    Result clear() noexcept
    {
        if (!isOwnerThread())
            return {Status::wrongThread};
        Result firstError;
        for (auto item = bindings.begin(); item != bindings.end();) {
            const auto current = item++;
            current->second.active = false;
            const auto result = remove(current);
            if (firstError && !result)
                firstError = result;
        }
        return firstError;
    }

    bool dispatch(int id, KeyChord chord) noexcept
    {
        if (!isOwnerThread() || (guard && !guard(guardContext)))
            return false;
        const auto item = bindings.find(id);
        if (item == bindings.end() || !item->second.active || !(item->second.chord == chord))
            return false;
        if (callback)
            callback(context, item->second.action);
        return true;
    }

private:
    struct Binding {
        Action action;
        KeyChord chord;
        bool active;
    };
    using Iterator = std::map<int, Binding>::iterator;

    bool isOwnerThread() const noexcept { return ownerThread == GetCurrentThreadId(); }

    // The one id of an action. New actions take the next free id. nullopt means the range is full.
    std::optional<int> osIdFor(Action action)
    {
        const auto known = osIds.find(action);
        if (known != osIds.end())
            return known->second;
        if (nextId > maxHotkeyId)
            return std::nullopt;
        osIds.emplace(action, nextId);
        return nextId++;
    }

    // Register `chord` on `id` and track it. A refused registration tracks nothing.
    Result place(int id, Action action, KeyChord chord)
    {
        const auto error = registrar->add(id, chord);
        if (error != ERROR_SUCCESS)
            return {error == ERROR_HOTKEY_ALREADY_REGISTERED ? Status::clash : Status::win32Failure, error};
        try {
            bindings.emplace(id, Binding{action, chord, true});
        } catch (...) {
            registrar->remove(id);
            throw;
        }
        return {};
    }

    Result remove(Iterator item) noexcept
    {
        const auto error = registrar->remove(item->first);
        if (error != ERROR_SUCCESS && error != ERROR_HOTKEY_NOT_REGISTERED)
            return {Status::win32Failure, error};
        bindings.erase(item);
        return {};
    }

    static void forwardPress(void* context, int id, KeyChord chord) noexcept
    {
        static_cast<Hotkeys*>(context)->dispatch(id, chord);
    }

    const DWORD ownerThread = GetCurrentThreadId();
    std::unique_ptr<Registrar> registrar;
    Callback callback;
    void* context;
    PressGuard guard;
    void* guardContext;
    std::map<int, Binding> bindings;   // Windows id -> what it holds. An inactive entry is a release that failed.
    std::map<Action, int> osIds;       // action -> its one Windows id
    int nextId = 1;
};


// What the foreground window says. noWindow = nothing to read (a desktop switch): keep the last state.
// unknown = a window exists but its process cannot be read (protected anti-cheat games): pause, which is game-safe.
enum class FocusState { allowed, listedGame, unknown, noWindow };

class FocusSource {
public:
    virtual ~FocusSource() = default;
    virtual FocusState current() const noexcept = 0;
};

// What the OS tells us about the foreground window. Faked in tests.
struct ForegroundProcess {
    enum class Kind { none, unreadable, exe };
    Kind kind = Kind::none;
    std::wstring exe;   // basename, for Kind::exe
};

class ProcessProbe {
public:
    virtual ~ProcessProbe() = default;
    // The process that owns the foreground window.
    virtual ForegroundProcess foreground() const = 0;
    // For a Store (UWP) window: the real app process hosted inside the frame window. none when it cannot be found.
    virtual ForegroundProcess hostedApp() const = 0;
};

namespace detail {

inline bool sameName(std::wstring_view a, std::wstring_view b) noexcept
{
    return a.size() == b.size()
        && CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

inline ForegroundProcess exeOfProcess(DWORD pid)
{
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {ForegroundProcess::Kind::unreadable, {}};
    wchar_t path[1024];
    DWORD length = static_cast<DWORD>(std::size(path));
    const BOOL gotPath = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    if (!gotPath)
        return {ForegroundProcess::Kind::unreadable, {}};
    std::wstring_view name(path, length);
    const auto slash = name.find_last_of(L"\\/");
    if (slash != std::wstring_view::npos)
        name.remove_prefix(slash + 1);
    return {ForegroundProcess::Kind::exe, std::wstring(name)};
}

class Win32ProcessProbe final : public ProcessProbe {
public:
    ForegroundProcess foreground() const override
    {
        const HWND window = GetForegroundWindow();
        DWORD pid = 0;
        if (!window || !GetWindowThreadProcessId(window, &pid) || !pid)
            return {};
        auto found = exeOfProcess(pid);
        // The foreground moved while we read it. The foreground event will run this again.
        if (GetForegroundWindow() != window)
            return {};
        return found;
    }

    ForegroundProcess hostedApp() const override
    {
        const HWND window = GetForegroundWindow();
        DWORD framePid = 0;
        if (!window || !GetWindowThreadProcessId(window, &framePid))
            return {};
        struct Search { DWORD framePid; ForegroundProcess found; } search{framePid, {}};
        EnumChildWindows(window, [](HWND child, LPARAM data) -> BOOL {
            auto& state = *reinterpret_cast<Search*>(data);
            DWORD pid = 0;
            if (!GetWindowThreadProcessId(child, &pid) || !pid || pid == state.framePid)
                return TRUE;
            state.found = exeOfProcess(pid);
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.found;
    }
};

} // namespace detail

class Win32FocusSource final : public FocusSource {
public:
    Win32FocusSource() : probe(&ownProbe) {}
    explicit Win32FocusSource(const ProcessProbe& custom) : probe(&custom) {}
    Win32FocusSource(const Win32FocusSource&) = delete;
    Win32FocusSource& operator=(const Win32FocusSource&) = delete;

    // Store executable basenames, such as Game-Win64-Shipping.exe.
    void setGames(std::vector<std::wstring> names) { games = std::move(names); }

    FocusState current() const noexcept override
    {
        if (games.empty())
            return FocusState::allowed;
        try {
            auto seen = probe->foreground();
            if (seen.kind == ForegroundProcess::Kind::none)
                return FocusState::noWindow;
            if (seen.kind == ForegroundProcess::Kind::unreadable)
                return FocusState::unknown;
            // A Store game runs inside ApplicationFrameHost.exe. Look at the app hosted in that window.
            if (detail::sameName(seen.exe, L"ApplicationFrameHost.exe")) {
                const auto inner = probe->hostedApp();
                if (inner.kind == ForegroundProcess::Kind::unreadable)
                    return FocusState::unknown;
                if (inner.kind == ForegroundProcess::Kind::exe)
                    seen = inner;
            }
            for (const auto& game : games)
                if (detail::sameName(game, seen.exe))
                    return FocusState::listedGame;
            return FocusState::allowed;
        } catch (...) {
            return FocusState::unknown;
        }
    }

private:
    detail::Win32ProcessProbe ownProbe;
    const ProcessProbe* probe;
    std::vector<std::wstring> games;
};

inline std::string_view statusMessage(Status status) noexcept
{
    switch (status) {
        case Status::ok: return "Shortcut is active.";
        case Status::invalidChord: return "Enter a shortcut such as Ctrl+Alt+F13.";
        case Status::clash: return "Shortcut already in use.";
        case Status::pausedForGame: return "Shortcuts are paused while a listed game has focus.";
        case Status::focusUnknown: return "Shortcuts are paused because Windows could not identify the active app.";
        case Status::releaseFailed: return "Windows could not release a shortcut.";
        case Status::focusMonitorFailed: return "Windows could not start shortcut focus monitoring.";
        case Status::notBound: return "No shortcut assigned.";
        case Status::idsExhausted: return "Restart EZ Sound to reactivate shortcuts.";
        case Status::saveFailed: return "EZ Sound could not save the shortcut.";
        case Status::notOwner: return "Another EZ Sound window owns the shortcuts.";
        case Status::off: return "Shortcuts are off.";
        case Status::wrongThread:
        case Status::win32Failure: return "Shortcut unavailable.";
    }
    return "Shortcut unavailable.";
}

namespace detail {

// Foreground hooks do not carry a context pointer, so the callback finds its owner by hook handle.
// One registry per thread: every owner on that thread has its own entry.
template<class Owner>
class HookRegistry {
public:
    void add(HWINEVENTHOOK hook, Owner* owner) { owners[hook] = owner; }
    void remove(HWINEVENTHOOK hook) noexcept { owners.erase(hook); }
    Owner* find(HWINEVENTHOOK hook) const noexcept
    {
        const auto item = owners.find(hook);
        return item == owners.end() ? nullptr : item->second;
    }

private:
    std::map<HWINEVENTHOOK, Owner*> owners;
};

} // namespace detail

// Own on the message thread. Keep focus and callback context alive until teardown.
class GameSafeHotkeys final {
public:
    GameSafeHotkeys(FocusSource& focus, Hotkeys::Callback callback, void* context = nullptr)
        : focus(focus), active(callback, context, allowPress, this)
    {
        hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                               foregroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (hook)
            hooks.add(hook, this);
        monitorAvailable = hook != nullptr;
    }

    GameSafeHotkeys(std::unique_ptr<Registrar> registrar, FocusSource& focus,
                    Hotkeys::Callback callback, void* context = nullptr)
        : focus(focus), active(std::move(registrar), callback, context, allowPress, this)
    {
    }

    ~GameSafeHotkeys()
    {
        if (!onOwnerThread())
            std::terminate();
        if (hook) {
            hooks.remove(hook);
            UnhookWinEvent(hook);
        }
    }

    Result bind(Action action, std::string_view text)
    {
        if (!onOwnerThread())
            return {Status::wrongThread};
        const auto parsed = parse(text);
        if (!parsed)
            return {Status::invalidChord};
        return bind(action, *parsed);
    }

    Result bind(Action action, KeyChord requested)
    {
        if (!onOwnerThread())
            return {Status::wrongThread};
        if (!valid(requested))
            return {Status::invalidChord};
        const auto chord = std::optional<KeyChord>(requested);
        for (const auto& entry : configured)
            if (entry.first != action && entry.second.chord == *chord)
                return {Status::clash};

        const auto ready = refreshFocus();
        if (!ready)
            return ready;
        auto [row, inserted] = configured.try_emplace(action, Row{*chord, {}});
        if (suspended) {
            row->second = Row{*chord, {}};
            return {};
        }

        Result result;
        try {
            result = active.bind(action, *chord);
        } catch (const std::bad_alloc&) {
            result = {Status::win32Failure, ERROR_OUTOFMEMORY};
        }
        if (result)
            row->second = Row{*chord, {}};
        else if (inserted)
            configured.erase(row);
        else if (row->second.chord == *chord || !active.bound(action))
            row->second.result = result;   // a refused change, or the old chord could not be put back
        return result;
    }

    Result unbind(Action action) noexcept
    {
        if (!onOwnerThread())
            return {Status::wrongThread};
        // Keep the saved row if the OS release must be retried.
        const auto result = active.unbind(action);
        if (result)
            configured.erase(action);
        return result;
    }

    Result refreshFocus() noexcept
    {
        if (!onOwnerThread())
            return {Status::wrongThread};
        if (!monitorAvailable)
            return {Status::focusMonitorFailed};
        const auto seen = focus.current();
        if (seen != FocusState::noWindow)   // no foreground window (a desktop switch): keep the last state
            focusState = seen;
        if (focusState != FocusState::allowed || releaseError != ERROR_SUCCESS) {
            if (!suspended || releaseError != ERROR_SUCCESS) {
                suspended = true;
                const auto result = active.clear();
                releaseError = result.nativeError;
                if (!result)
                    return {Status::releaseFailed, releaseError};
            }
            if (focusState != FocusState::allowed)
                return {};
        }
        if (suspended) {
            suspended = false;
            for (auto& entry : configured) {
                try {
                    entry.second.result = active.bind(entry.first, entry.second.chord);
                } catch (const std::bad_alloc&) {
                    entry.second.result = {Status::win32Failure, ERROR_OUTOFMEMORY};
                }
            }
        }
        return {};
    }

    Result status(Action action) const noexcept
    {
        if (!onOwnerThread())
            return {Status::wrongThread};
        if (!monitorAvailable)
            return {Status::focusMonitorFailed};
        if (releaseError != ERROR_SUCCESS)
            return {Status::releaseFailed, releaseError};
        const auto row = configured.find(action);
        if (row == configured.end())
            return {Status::notBound};
        if (suspended)
            return {focusState == FocusState::listedGame ? Status::pausedForGame : Status::focusUnknown};
        return row->second.result;
    }

    bool dispatch(int id, KeyChord chord) noexcept { return active.dispatch(id, chord); }

private:
    struct Row { KeyChord chord; Result result; };

    bool onOwnerThread() const noexcept { return GetCurrentThreadId() == ownerThread; }

    static bool allowPress(void* context) noexcept
    {
        auto& self = *static_cast<GameSafeHotkeys*>(context);
        return self.refreshFocus() && !self.suspended;
    }

    static void CALLBACK foregroundChanged(HWINEVENTHOOK source, DWORD, HWND, LONG, LONG, DWORD, DWORD) noexcept
    {
        if (auto* owner = hooks.find(source))
            owner->refreshFocus();
    }

    const DWORD ownerThread = GetCurrentThreadId();
    FocusSource& focus;
    Hotkeys active;
    std::map<Action, Row> configured;
    HWINEVENTHOOK hook = nullptr;
    inline static thread_local detail::HookRegistry<GameSafeHotkeys> hooks;
    bool monitorAvailable = true;
    bool suspended = false;
    FocusState focusState = FocusState::allowed;
    DWORD releaseError = ERROR_SUCCESS;
};

} // namespace ezsound::hotkeys
