// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ChildProcess.h"
#include "Route.h"
#include <cstdlib>
#include <string>

// A second process of this exe that restores what its parent changed when the parent ends by any means.
namespace ez::ownaudio::wasapi {

// Not 3: abort() and a start with no arguments end with 3 too.
inline constexpr int watchdogJobRestricted = 75;

// The parent side. `mode` is the first argument that the app's main entry dispatches to watchdogChild.
class Watchdog {
public:
    explicit Watchdog(const wchar_t* mode) : mode_(mode) {}

    WatchdogStart start() {
        SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        const auto ready = requireHandle(CreateEventW(&inheritable, TRUE, FALSE, nullptr), "Watchdog ready event");
        dismiss_ = requireHandle(CreateEventW(&inheritable, TRUE, FALSE, nullptr), "Watchdog dismiss event");
        retire_ = requireHandle(CreateEventW(&inheritable, TRUE, FALSE, nullptr), "Watchdog retire event");
        const auto parent = inheritableParent();
        HANDLE inheritance[] = {parent.get(), ready.get(), dismiss_.get(), retire_.get()};
        const auto arg = [](HANDLE h) { return L" " + std::to_wstring(reinterpret_cast<UINT_PTR>(h)); };
        try {
            // Keep both stop events in the final argument to the app's watchdog entry point.
            auto child = launchIndependentChild(mode_ +
                arg(parent.get()) + arg(ready.get()) + arg(dismiss_.get()) + L":" +
                std::to_wstring(reinterpret_cast<UINT_PTR>(retire_.get())), inheritance, CREATE_NO_WINDOW);
            process_ = std::move(child.process);
        } catch (const JobBreakawayDenied&) {
            return WatchdogStart::jobRestricted;
        }
        const HANDLE waits[] = {process_.get(), ready.get()};
        const auto result = WaitForMultipleObjects(2, waits, FALSE, 2000);
        if (result == WAIT_OBJECT_0) {
            DWORD code = 0;
            retire();
            return GetExitCodeProcess(process_.get(), &code) && code == static_cast<DWORD>(watchdogJobRestricted)
                ? WatchdogStart::jobRestricted : WatchdogStart::failed;
        }
        if (result != WAIT_OBJECT_0 + 1 || !alive()) {
            retire();
            return WatchdogStart::failed;
        }
        return WatchdogStart::ready;
    }

    bool alive() const {
        return process_ && WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT;
    }

    void dismiss() noexcept {
        if (dismiss_) SetEvent(dismiss_.get());
    }

    void retire() noexcept {
        if (retire_) SetEvent(retire_.get());
    }

private:
    const std::wstring mode_;
    Handle process_, dismiss_, retire_;
};

inline HANDLE handleFromArg(const wchar_t* value)
{
    if (!value || !*value) return nullptr;
    for (const auto* ch = value; *ch; ++ch)
        if (*ch < L'0' || *ch > L'9') return nullptr;
    wchar_t* end = nullptr;
    const auto raw = std::wcstoull(value, &end, 10);
    if (!raw || *end || raw > UINTPTR_MAX) return nullptr;
    return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(raw));
}

// The child side. `restore` runs only when the parent ended without a dismissal.
inline int watchdogChild(const wchar_t* parentArg, const wchar_t* readyArg, const wchar_t* stopEventsArg,
                         const std::function<bool()>& restore)
{
    const std::wstring stopEvents(stopEventsArg ? stopEventsArg : L"");
    const auto separator = stopEvents.find(L':');
    if (separator == std::wstring::npos) return 2;
    Handle parent(handleFromArg(parentArg));
    Handle ready(handleFromArg(readyArg));
    Handle dismiss(handleFromArg(stopEvents.substr(0, separator).c_str()));
    Handle retire(handleFromArg(stopEvents.c_str() + separator + 1));
    if (!parent || !ready || !dismiss || !retire || !GetProcessId(parent.get()) ||
        GetProcessId(parent.get()) == GetCurrentProcessId())
        return 2;
    BOOL inJob = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &inJob)) return 2;
    if (inJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        if (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr) ||
            !helperJobIsHarmless(limits.BasicLimitInformation.LimitFlags))
            return watchdogJobRestricted;
    }
    if (!SetEvent(ready.get())) return 2;
    // Honor completed cleanup even if the parent exits before the child wakes.
    const HANDLE waits[] = {dismiss.get(), retire.get(), parent.get()};
    const auto result = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
    const auto event = result == WAIT_OBJECT_0 ? WatchdogEvent::dismissed :
        result == WAIT_OBJECT_0 + 1 ? WatchdogEvent::retired :
        result == WAIT_OBJECT_0 + 2 ? WatchdogEvent::parentExited : WatchdogEvent::waitFailed;
    return finishWatchdog(event, restore);
}

} // namespace ez::ownaudio::wasapi
