// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "EZHotkeys.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "EZEdition.h"

// Settings layer over GameSafeHotkeys: stable action IDs, saved chords, the game list, the global Off switch,
// the owner lease shared by both GUI hosts, and visible per-action status.
// Plain C++ and Win32 only. The caller supplies persistence (`SaveFn`), so tests never touch real settings.
// Create, use and destroy it on the message thread.
namespace ezsound::hotkeys {

// What is written to console-settings.json. `chords` maps a stable action ID to its chord text.
struct Persisted {
    std::map<std::string, std::string> chords;
    bool enabled = true;
    std::vector<std::wstring> games;   // executable basenames, such as Game-Win64-Shipping.exe
    int version = 0;                   // 0 = FxSound packed values were not imported yet
};
using SaveFn = std::function<bool(const Persisted&)>;

inline constexpr int currentSettingsVersion = 1;

struct BuiltInAction {
    const char* id;
    Action action;
    const char* label;
};
// IDs and numbers never change. "mute:listening" and "listening:ab" keep the keys older settings files already use.
inline constexpr BuiltInAction builtInActions[] = {
    {"dsp:onoff", 10, "Turn the equalizer on or off"},
    {"dsp:openclose", 11, "Show or hide EZ Sound"},
    {"dsp:nextpreset", 12, "Next sound preset"},
    {"dsp:previouspreset", 13, "Previous sound preset"},
    {"dsp:nextoutput", 14, "Switch to the next output"},
};
inline constexpr int firstDynamicAction = 100;

// One process-wide owner. A second GUI host sees notOwner and registers nothing.
class OwnerLease final {
public:
    explicit OwnerLease(std::wstring leaseName = L"Local\\EZSoundHotkeyOwner") : name(std::move(leaseName)) {}
    OwnerLease(const OwnerLease&) = delete;
    OwnerLease& operator=(const OwnerLease&) = delete;
    ~OwnerLease() { release(); }

    bool acquire() noexcept
    {
        if (handle)
            return true;
        const HANDLE created = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!created)
            return false;
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(created);
            return false;
        }
        handle = created;
        return true;
    }
    void release() noexcept
    {
        if (handle)
            CloseHandle(handle);
        handle = nullptr;
    }
    bool held() const noexcept { return handle != nullptr; }

private:
    std::wstring name;   // owned copy: a caller may pass a temporary
    HANDLE handle = nullptr;
};

struct GameListResult {
    bool ok = false;
    std::string message;
    std::vector<std::wstring> names;   // cleaned list, in the order given
};

// Accepts executable basenames only. Rejects paths, wildcards and control characters.
inline GameListResult validateGames(const std::vector<std::wstring>& input)
{
    constexpr size_t maxGames = 64;
    GameListResult out;
    for (const auto& raw : input) {
        size_t first = 0, last = raw.size();
        while (first < last && raw[first] == L' ')
            ++first;
        while (last > first && raw[last - 1] == L' ')
            --last;
        const std::wstring name = raw.substr(first, last - first);
        if (name.empty())
            continue;
        const bool badChar = std::any_of(name.begin(), name.end(), [](wchar_t c) {
            return c < 0x20 || wcschr(L"\\/:*?\"<>|", c) != nullptr;
        });
        const std::wstring suffix = L".exe";
        const bool exe = name.size() > suffix.size()
            && CompareStringOrdinal(name.data() + name.size() - suffix.size(), static_cast<int>(suffix.size()),
                                    suffix.data(), static_cast<int>(suffix.size()), TRUE) == CSTR_EQUAL;
        if (badChar || !exe || name.size() > 255) {
            out.message = "Enter an executable name such as Game-Win64-Shipping.exe.";
            return out;
        }
        const bool duplicate = std::any_of(out.names.begin(), out.names.end(), [&](const std::wstring& seen) {
            return detail::sameName(seen, name);
        });
        if (duplicate)
            continue;
        if (out.names.size() == maxGames) {
            out.message = "The game list is full.";
            return out;
        }
        out.names.push_back(name);
    }
    out.ok = true;
    return out;
}

class HotkeySettings final {
public:
    using Dispatch = std::function<void(const std::string& actionId)>;
    using RegistrarFactory = std::function<std::unique_ptr<Registrar>()>;

    // `focus` and `factory` are for tests. Production passes neither: Win32 focus and real registrations.
    HotkeySettings(Persisted initial, SaveFn save, Dispatch dispatch, FocusSource* focus = nullptr,
                   RegistrarFactory factory = {}, std::wstring leaseName = L"Local\\EZSoundHotkeyOwner")
        : state(std::move(initial)), saveFn(std::move(save)), dispatch(std::move(dispatch)),
          focusSource(focus ? focus : &win32Focus), registrarFactory(std::move(factory)), lease(std::move(leaseName))
    {
        win32Focus.setGames(state.games);
        for (const auto& item : builtInActions) {
            ids.emplace(item.id, item.action);
            names.emplace(item.action, item.id);
        }
    }
    HotkeySettings(const HotkeySettings&) = delete;
    HotkeySettings& operator=(const HotkeySettings&) = delete;

    // Destroys the service first, then releases the lease.
    ~HotkeySettings() { stop(); }

    // A host that runs only some actions (the fallback GUI runs the five DSP actions) names them here, before start().
    // Other actions stay saved and visible but are never registered by this host.
    void onlyActions(std::function<bool(const std::string&)> predicate) { handled = std::move(predicate); }

    const Persisted& saved() const noexcept { return state; }
    bool enabled() const noexcept { return state.enabled; }
    bool ownsShortcuts() const noexcept { return lease.held(); }
    bool running() const noexcept { return service != nullptr; }

    // Import FxSound packed hotkeys (mod << 16 | vk) once. `packed` has one entry per dsp:* action. Zero is an explicit clear.
    // Mixer assignments that already exist win. Call before start().
    // `legacyChoice` is only what the user chose in the old On/Off switch. `supported` is whether this PC can run
    // shortcuts at all (FxSound canSupportHotkeys). It is NOT saved: a first launch on a PC without support must not
    // write Off for good. Pass `supported` on every launch, also after the import is done.
    bool importLegacy(const std::map<std::string, int>& packed, bool legacyChoice, bool supported)
    {
        hostSupported = supported;
        if (state.version >= currentSettingsVersion)
            return true;
        Persisted next = state;
        for (const auto& item : packed) {
            if (next.chords.count(item.first) || item.second == 0)
                continue;
            const KeyChord chord{static_cast<UINT>((item.second >> 16) & 7), static_cast<UINT>(item.second & 0xff)};
            if (!valid(chord) || chordTaken(next, item.first, chord))
                continue;
            next.chords[item.first] = format(chord);
        }
        next.enabled = next.enabled && legacyChoice;
        next.version = currentSettingsVersion;
        return commit(next);
    }

    // Start registering. Does nothing when shortcuts are off. A second GUI host does not get the lease.
    Result start()
    {
        if (!state.enabled)
            return {Status::off};
        return startService();
    }

    // Safe to call twice. Failed registrations are retried by the next start().
    void stop() noexcept
    {
        service.reset();
        lease.release();
        failed.clear();
    }

    Result setEnabled(bool on)
    {
        if (on == state.enabled)
            return on ? start() : Result{Status::off};
        Persisted next = state;
        next.enabled = on;
        if (!commit(next))
            return {Status::saveFailed};
        if (!on) {
            stop();   // The service goes before Off is reported.
            return {Status::off};
        }
        return startService();
    }

    Result assign(const std::string& id, std::string_view text)
    {
        const auto chord = parse(text);
        if (!chord)
            return {Status::invalidChord};
        if (chordTaken(state, id, *chord))
            return {Status::clash};
        const Action action = actionFor(id);
        const auto prior = state.chords.find(id);
        const std::string priorText = prior == state.chords.end() ? std::string{} : prior->second;

        if (live(id)) {
            // Register before committing, so a clash never reaches the settings file.
            const auto bound = service->bind(action, *chord);
            if (!bound)
                return bound;
        }
        Persisted next = state;
        next.chords[id] = format(*chord);
        if (!commit(next)) {
            const auto restored = restore(id, action, priorText);
            if (!restored)
                failed[id] = restored;   // keep the rollback failure visible
            return {Status::saveFailed};
        }
        failed.erase(id);
        return {};
    }

    Result clear(const std::string& id)
    {
        const auto row = state.chords.find(id);
        if (row == state.chords.end())
            return {};
        const Action action = actionFor(id);
        if (live(id)) {
            const auto released = service->unbind(action);
            if (!released)
                return released;
        }
        const std::string priorText = row->second;
        Persisted next = state;
        next.chords.erase(id);
        if (!commit(next)) {
            const auto restored = restore(id, action, priorText);
            if (!restored)
                failed[id] = restored;
            return {Status::saveFailed};
        }
        failed.erase(id);
        return {};
    }

    GameListResult setGames(const std::vector<std::wstring>& list)
    {
        auto checked = validateGames(list);
        if (!checked.ok)
            return checked;
        Persisted next = state;
        next.games = checked.names;
        if (!commit(next)) {
            checked.ok = false;
            checked.message = "EZ Sound could not save the game list.";
            return checked;
        }
        win32Focus.setGames(state.games);
        if (service)
            service->refreshFocus();
        return checked;
    }

    // Timer tick and "Retry" button. Retries a failed release, then every registration that failed.
    Result retry()
    {
        if (!service)
            return state.enabled ? Result{lease.held() ? Status::win32Failure : Status::notOwner} : Result{Status::off};
        const auto focus = service->refreshFocus();
        for (const auto& row : state.chords) {
            const auto chord = parse(row.second);
            if (!chord || !live(row.first))
                continue;
            const auto found = failed.find(row.first);
            const bool needs = found != failed.end() || !service->status(actionFor(row.first));
            if (!needs)
                continue;
            const auto result = service->bind(actionFor(row.first), *chord);
            if (result)
                failed.erase(row.first);
            else
                failed[row.first] = result;
        }
        return focus;
    }
    Result refresh() noexcept { return service ? service->refreshFocus() : Result{}; }

    Result status(const std::string& id) const
    {
        if (!state.enabled)
            return {Status::off};
        const auto row = state.chords.find(id);
        if (row == state.chords.end())
            return {Status::notBound};
        if (!parse(row->second))
            return {Status::invalidChord};
        if (!hostSupported)
            return {Status::win32Failure, ERROR_NOT_SUPPORTED};
        if (!lease.held() || !service)
            return {Status::notOwner};
        if (!live(id))
            return {Status::notBound};
        const auto failure = failed.find(id);
        if (failure != failed.end())
            return failure->second;
        const auto action = ids.find(id);
        if (action == ids.end())
            return {Status::notBound};
        return service->status(action->second);
    }
    std::string_view statusText(const std::string& id) const { return statusMessage(status(id).status); }

    // Chord text exactly as saved, even when it cannot be parsed. Unresolved text stays visible and inactive.
    std::string chordText(const std::string& id) const
    {
        const auto row = state.chords.find(id);
        return row == state.chords.end() ? std::string{} : row->second;
    }

    Action actionFor(const std::string& id)
    {
        const auto known = ids.find(id);
        if (known != ids.end())
            return known->second;
        const Action action = nextDynamic++;
        ids.emplace(id, action);
        names.emplace(action, id);
        return action;
    }

private:
    friend struct HotkeySettingsTestAccess;   // defined by the tests only: deliver a press, read focus


    Result startService()
    {
        if (service)
            return {};
        if (!hostSupported)
            return {Status::win32Failure, ERROR_NOT_SUPPORTED};
        if (!lease.acquire())
            return {Status::notOwner};
        try {
            service = registrarFactory
                ? std::make_unique<GameSafeHotkeys>(registrarFactory(), *focusSource, &HotkeySettings::pressed, this)
                : std::make_unique<GameSafeHotkeys>(*focusSource, &HotkeySettings::pressed, this);
        } catch (const std::bad_alloc&) {
            lease.release();
            return {Status::win32Failure, ERROR_OUTOFMEMORY};
        }
        failed.clear();
        for (const auto& row : state.chords) {
            const auto chord = parse(row.second);
            if (!chord || !live(row.first))
                continue;   // unresolved text stays saved and visible, never registered
            const auto result = service->bind(actionFor(row.first), *chord);
            if (!result)
                failed[row.first] = result;
        }
        return service->refreshFocus();
    }

    bool live(const std::string& id) const { return service && (!handled || handled(id)); }

    bool commit(const Persisted& next)
    {
        if (saveFn && !saveFn(next))
            return false;
        state = next;
        return true;
    }

    // Put the prior assignment back after a failed save.
    Result restore(const std::string& id, Action action, const std::string& priorText)
    {
        if (!live(id))
            return {};
        const auto priorChord = parse(priorText);
        return priorChord ? service->bind(action, *priorChord) : service->unbind(action);
    }

    static bool chordTaken(const Persisted& where, const std::string& exceptId, KeyChord chord)
    {
        for (const auto& row : where.chords) {
            if (row.first == exceptId)
                continue;
            const auto other = parse(row.second);
            if (other && *other == chord)
                return true;
        }
        return false;
    }

    static void pressed(void* context, Action action) noexcept
    {
        auto& self = *static_cast<HotkeySettings*>(context);
        const auto name = self.names.find(action);
        if (name == self.names.end() || !self.dispatch)
            return;
        try {
            self.dispatch(name->second);
        } catch (...) {
        }
    }

    Persisted state;
    bool hostSupported = true;
    SaveFn saveFn;
    Dispatch dispatch;
    Win32FocusSource win32Focus;
    FocusSource* focusSource;
    RegistrarFactory registrarFactory;
    std::function<bool(const std::string&)> handled;   // empty = every action
    OwnerLease lease;
    std::map<std::string, Action> ids;
    std::map<Action, std::string> names;
    std::map<std::string, Result> failed;
    Action nextDynamic = firstDynamicAction;
    std::unique_ptr<GameSafeHotkeys> service;   // declared last: destroyed first
};

} // namespace ezsound::hotkeys
