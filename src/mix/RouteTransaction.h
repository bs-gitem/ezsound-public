// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ez::routeTransaction {
using Pid = std::uint32_t;
struct Change {
    Pid pid;
    std::uint64_t instance;
    int role;
    std::wstring before;
    std::wstring target;
};
struct Result {
    bool succeeded = false;
    bool wrote = false;
    bool rollbackComplete = true;
};

template<class Read, class Write>
Result apply(const std::vector<Change>& plan, Read&& read, Write&& write)
{
    Result result;
    if (plan.empty()) return result;
    std::wstring found;
    for (const auto& entry : plan)
        if (!read(entry, found) || found != entry.before) return result;

    bool assigned = true;
    for (const auto& entry : plan) {
        if (entry.before == entry.target) continue;
        result.wrote = true;
        if (!write(entry, entry.target)) { assigned = false; break; }
    }
    if (assigned)
        for (const auto& entry : plan)
            if (!read(entry, found) || found != entry.target) { assigned = false; break; }
    result.succeeded = assigned;
    if (assigned || !result.wrote) return result;

    // A policy write can affect another instance of the app. Restore all changed entries.
    for (auto it = plan.rbegin(); it != plan.rend(); ++it)
        if (!read(*it, found) || found != it->before) write(*it, it->before);
    for (const auto& entry : plan)
        if (!read(entry, found) || found != entry.before) result.rollbackComplete = false;
    return result;
}

inline std::vector<Pid> unique(const std::vector<Pid>& pids)
{
    std::set<Pid> seen;
    std::vector<Pid> result;
    for (const auto pid : pids)
        if (pid && seen.insert(pid).second) result.push_back(pid);
    return result;
}

inline int check()
{
    using Key = std::pair<Pid,int>;
    const auto pids = unique({21,52,21,0,52});
    std::vector<Change> plan;
    std::map<Key,std::wstring> original;
    for (const auto pid : pids) for (const int role : {0,1}) {
        const auto previous = pid == 52 && role == 0 ? std::wstring() : std::to_wstring(pid*10+role);
        plan.push_back({pid,1,role,previous,L"target"});
        original[{pid,role}] = previous;
    }
    int failed = pids == std::vector<Pid>{21,52} ? 0 : 1;
    for (const int failure : {0,2,3,4,5}) {
        auto state = original;
        int writes = 0;
        const auto read = [&](const Change& entry, std::wstring& output) {
            output = state.at({entry.pid,entry.role}); return true;
        };
        const auto write = [&](const Change& entry, const std::wstring& value) {
            const Key key{entry.pid,entry.role};
            if (value == L"target") {
                ++writes;
                if (failure == 4 && writes == 4) return true; // acknowledged without setting
                state[key] = value;
                return !((failure == 2 && writes == 2) || (failure == 3 && writes == 3) ||
                         (failure == 5 && writes == 2));
            }
            if (failure == 5 && key == Key{21,1}) return false;
            state[key] = value;
            return true;
        };
        const auto result = apply(plan,read,write);
        if (failure == 0) {
            if (!result.succeeded || writes != 4) ++failed;
            auto restore = plan;
            for (auto& entry : restore) entry.before.swap(entry.target);
            if (!apply(restore,read,write).succeeded || state != original) ++failed;
        } else if (result.succeeded || !result.wrote ||
                   result.rollbackComplete != (failure != 5) ||
                   (failure != 5 && state != original)) ++failed;
    }
    auto drifted = original;
    drifted[{21,0}] = L"external change";
    const auto conflict = apply(plan,[&](const Change& entry,std::wstring& result) {
        result=drifted.at({entry.pid,entry.role}); return true;
    },[](const Change&,const std::wstring&) {return false;});
    if(conflict.succeeded || conflict.wrote) ++failed;
    std::printf("%s app-route-rollback-check: dedupe, two roles, readback and rollback; %d failed\n",
                failed?"FAIL":"PASS",failed);
    return failed?2:0;
}
}
