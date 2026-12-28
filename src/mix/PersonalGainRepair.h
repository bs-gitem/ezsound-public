#pragma once

#include <array>
#include <cmath>

namespace ez::personalGainRepair {
using Pair=std::array<int,2>;
constexpr int unity=1<<24;
constexpr int measured=unity/16;
inline int adjusted() {
    return static_cast<int>(std::lround(measured*std::pow(10.0,6.0/20.0)));
}
enum class Result { applied, unchanged, conflict, rolledBack, rollbackIncomplete };

template<typename Read,typename Write>
Result adjustPair(Read&& read,Write&& write,bool rollback=false) {
    const int goal=rollback?measured:adjusted();
    const int expected=rollback?adjusted():measured;
    const Pair before{read(0),read(1)};
    if (before==Pair{goal,goal}) return Result::unchanged;
    for (const auto gain:before)
        if (gain!=expected && !(rollback && gain==goal)) return Result::conflict;

    std::array<bool,2> attempted{};
    try {
        for (int side=0;side<2;++side) {
            if (before[side]==goal) continue;
            if (read(side)!=before[side]) throw Result::conflict;
            attempted[side]=true;
            write(side,goal);
            if (read(side)!=goal) throw Result::rollbackIncomplete;
        }
        if (Pair{read(0),read(1)}==Pair{goal,goal}) return Result::applied;
    } catch (...) {}

    bool restored=true;
    for (int side=0;side<2;++side) {
        if (!attempted[side]) continue;
        try {
            const auto current=read(side);
            if (current==before[side]) continue;
            if (current!=goal) {
                restored=false;
                continue;
            }
            write(side,before[side]);
            if (read(side)!=before[side]) restored=false;
        } catch (...) { restored=false; }
    }
    try { restored=restored && Pair{read(0),read(1)}==before; }
    catch (...) { restored=false; }
    return restored?Result::rolledBack:Result::rollbackIncomplete;
}

inline bool check() {
    Pair state{measured,measured};
    int writes=0;
    auto read=[&](int side){return state[side];};
    auto write=[&](int side,int gain){++writes;state[side]=gain;};
    const auto target=adjusted();
    if (target<=measured || target>=unity ||
        std::abs(20.0*std::log10(double(target)/measured)-6.0)>.00001) return false;
    if (adjustPair(read,write)!=Result::applied || state!=Pair{target,target} || writes!=2) return false;
    if (adjustPair(read,write)!=Result::unchanged || writes!=2) return false;
    if (adjustPair(read,write,true)!=Result::applied || state!=Pair{measured,measured}) return false;
    state={target,measured};
    if (adjustPair(read,write)!=Result::conflict ||
        adjustPair(read,write,true)!=Result::applied || state!=Pair{measured,measured}) return false;
    const auto rejectRight=[&](int side,int gain) {
        if (side==1 && gain==target) throw Result::conflict;
        write(side,gain);
    };
    if (adjustPair(read,rejectRight)!=Result::rolledBack || state!=Pair{measured,measured}) return false;
    const auto externalChange=[&](int side,int gain) {
        if (side==1 && gain==target) { state[0]=unity; throw Result::conflict; }
        write(side,gain);
    };
    if (adjustPair(read,externalChange)!=Result::rollbackIncomplete || state!=Pair{unity,measured}) return false;
    state={measured,measured};
    const auto externalOnUntouched=[&](int,int) {
        state[1]=target;
        throw Result::conflict;
    };
    if (adjustPair(read,externalOnUntouched)!=Result::rollbackIncomplete ||
        state!=Pair{measured,target}) return false;
    return true;
}
}
