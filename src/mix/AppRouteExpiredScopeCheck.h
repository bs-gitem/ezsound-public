// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace ez::apps {
// A policy fake keyed by executable (one fixture app), process and role.
template<class Backup>
int appRouteExpiredScopeCheck(const juce::File& stage)
{
    using namespace routeTransaction;
    juce::TemporaryFile saved(stage.getChildFile("app-route-check-" + juce::Uuid().toString() + ".json"));
    const auto file = saved.getFile();
    const juce::String exe = "fixture.exe";
    const std::vector<Change> original{
        {21, 101, eConsole, L"", L"first"},
        {21, 101, eMultimedia, L"music", L"first"}};
    const std::vector<Change> replacement{
        {52, 102, eConsole, L"first", L"second"},
        {52, 102, eMultimedia, L"first", L"second"}};
    bool oldExited = false;
    const auto expired = [&](Pid pid, std::uint64_t instance) {
        return oldExited && pid == 21 && instance == 101;
    };
    int failures = 0;
    const auto expect = [&](bool result, const char* detail) {
        if (result) return;
        ++failures;
        std::fprintf(stderr, "FAIL app-route-expired-scope-check: %s\n", detail);
    };
    Backup first(file, expired);
    expect(first.keepFirst(exe, original, 21), "save legacy scoped format");

    Backup savedScope(file, expired);
    auto undo = replacement;
    expect(savedScope.restoreSelectionError(exe, 21).isEmpty() &&
           !savedScope.restoreTargets(exe, undo) &&
           !savedScope.keepFirst(exe, replacement, 52),
           "active or unverified original still requires the exact PID and instance");
    oldExited = true;
    expect(savedScope.restoreSelectionError(exe, 21).contains("expired") &&
           savedScope.restoreSelectionError(exe, 52).isEmpty(),
           "expired original requires a different explicit PID");
    const auto selectorError = savedScope.restoreSelectionError(exe, 21);
    std::vector<Change> plan;
    if (selectorError.isEmpty()) plan = replacement;
    expect(plan.empty(), "expired CLI PID produces an empty plan before any write");
    const auto originalsByRole = [&](const auto& plan) {
        return plan[0].target.empty() && plan[1].target == L"music";
    };
    auto many = replacement;
    many.insert(many.end(), original.begin(), original.end());
    expect(!savedScope.restoreTargets(exe, many) && !savedScope.restoreTargets(exe, many, 52),
           "an expired scoped backup cannot apply a basename-wide undo");
    expect(savedScope.restoreTargets(exe, undo, 52) && originalsByRole(undo),
           "scoped undo can use a verified replacement PID");
    expect(!savedScope.restoreTargets("other.exe", undo, 52),
           "undo never falls back across executable names");

    auto reused = replacement;
    for (auto& entry : reused) entry.pid = 21;
    expect(!savedScope.restoreTargets(exe, reused, 21),
           "reused original PID cannot substitute for explicit replacement");

    expect(savedScope.keepFirst(exe, replacement, 52),
           "replacement apply accepts an expired scoped backup");
    std::map<int, std::wstring> policy{{eConsole, L"first"}, {eMultimedia, L"first"}};
    const auto read = [&](const Change& entry, std::wstring& value) {
        if (entry.pid != 52 || entry.instance != 102) return false;
        value = policy.at(entry.role);
        return true;
    };
    const auto write = [&](const Change& entry, const std::wstring& value) {
        if (entry.pid != 52 || entry.instance != 102) return false;
        policy.at(entry.role) = value;
        return true;
    };
    Backup rebound(file, expired);
    undo = replacement;
    for (auto& entry : undo) entry.before = entry.target;
    expect(apply(replacement, read, write).succeeded &&
           !rebound.restoreTargets(exe, undo) &&
           rebound.restoreTargets(exe, undo, 52) && originalsByRole(undo) &&
           apply(undo, read, write).succeeded && policy.at(eConsole).empty() &&
           policy.at(eMultimedia) == L"music" && rebound.clearRestored(exe, undo),
           "verified undo after reapply uses the new exact PID and retains first saved values");

    expect(rebound.keepFirst(exe, original, 21), "seed original scoped backup for broad apply");
    expect(rebound.keepFirst(exe, replacement), "later broad apply accepts expired scoped backup");
    expect(rebound.restoreTargets(exe, undo) && originalsByRole(undo),
           "broad backup preserves the original role values");
    std::printf("%s app-route-expired-scope-check: %d failed\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 2 : 0;
}

// CODEX-24 behaviour test. Mirrors the app-route-restore flow in AppRouter.h: restoreSelectionError first,
// then the plan is built from every session of the exe, then restoreTargets and apply. A write counter
// proves whether any policy write happens. Prints the plan size, the error text and the write count.
template<class Backup>
int appRouteExpiredUndoBehaviour(const juce::File& stage)
{
    using namespace routeTransaction;
    juce::TemporaryFile saved(stage.getChildFile("app-route-undo-" + juce::Uuid().toString() + ".json"));
    const auto file = saved.getFile();
    const juce::String exe = "fixture.exe";
    const std::vector<Change> original{
        {21, 101, eConsole, L"", L"first"},
        {21, 101, eMultimedia, L"music", L"first"}};
    bool oldExited = true;
    const auto expired = [&](Pid pid, std::uint64_t instance) { return oldExited && pid == 21 && instance == 101; };
    int failures = 0;
    Backup scoped(file, expired);
    if (!scoped.keepFirst(exe, original, 21)) { std::fprintf(stderr, "FAIL undo-behaviour: seed scoped backup\n"); return 2; }
    // Live sessions of the exe: the expired original (pid 21) is gone, a new instance (pid 52) plays.
    // A basename-wide plan would cover every session of the exe, as the pre-fix undo did.
    const std::vector<Change> allSessions{
        {21, 101, eConsole, L"first", L""}, {21, 101, eMultimedia, L"first", L"music"},
        {52, 102, eConsole, L"first", L""}, {52, 102, eMultimedia, L"first", L"music"}};
    for (const Pid selected : {Pid(21), Pid(0)}) {
        std::map<std::pair<Pid, int>, std::wstring> policy;
        for (const auto& e : allSessions) policy[{e.pid, e.role}] = e.before;
        int writes = 0;
        const auto read = [&](const Change& e, std::wstring& v) { v = policy.at({e.pid, e.role}); return true; };
        const auto write = [&](const Change& e, const std::wstring& v) { ++writes; policy.at({e.pid, e.role}) = v; return true; };
        std::vector<Change> plan;
        const auto error = scoped.restoreSelectionError(exe, selected);
        if (error.isEmpty()) {
            plan = allSessions;                      // the pre-fix path: basename-wide
            if (!scoped.restoreTargets(exe, plan, 0)) plan.clear();
        }
        bool applied = false;
        if (!plan.empty()) applied = apply(plan, read, write).succeeded;
        std::printf("CASE selected_pid=%u expired_original=%d error=\"%s\" plan_size=%zu write_calls=%d applied=%d\n",
                    unsigned(selected), int(oldExited), error.toRawUTF8(), plan.size(), writes, int(applied));
        const bool ok = error.isNotEmpty() && plan.empty() && writes == 0 &&
                        (selected ? error.contains("expired") : error.contains("explicit routing PID"));
        if (!ok) { ++failures; std::fprintf(stderr, "FAIL undo-behaviour: selected=%u widened or no error (plan=%zu writes=%d)\n",
                                            unsigned(selected), plan.size(), writes); }
    }
    std::printf("%s app-route-expired-undo-behaviour: %d failed\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 2 : 0;
}
}
