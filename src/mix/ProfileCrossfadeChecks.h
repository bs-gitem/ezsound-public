#pragma once
// ProfileCrossfadeChecks.h - standalone self-check for ProfileCrossfade. No device, no audio API.
#include <cstdio>
#include <algorithm>
#include "ProfileCrossfade.h"

namespace ez::xfadechecks {
using ez::mix::ProfileCrossfade;
using Levels = ProfileCrossfade::Levels;
static int g_fail = 0, g_n = 0;
#define XCHK(c, ...) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d %s | ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

inline Levels fill(int v) { Levels l; l.fill(v); return l; }

inline int run() {
    g_fail = g_n = 0;
    const int step = ProfileCrossfade::kStepMs, dur = ProfileCrossfade::kDefaultDurationMs;
    // endpoints exact: first tick(0) shows old levels, last tick shows new levels
    {
        Levels a = fill(10), b = fill(90); a[3] = 100; b[3] = 0;
        ProfileCrossfade x; x.start(a, b, dur);
        XCHK(x.current() == a, "start shows old levels");
        XCHK(x.tick(0) == a && !x.done(), "tick(0) is still old and not done");
        int t = 0; while (!x.done() && t < 10 * dur) { x.tick(step); t += step; }
        XCHK(x.done(), "fade finishes");
        XCHK(x.current() == b, "end levels are exact");
        XCHK(t >= dur && t < dur + step, "fade took %d ms", t);
    }
    // monotonic: rising channel never falls, falling channel never rises, always between the endpoints
    {
        Levels a = fill(0), b = fill(100); b[1] = 0; a[1] = 100; b[2] = 37; a[2] = 37;
        ProfileCrossfade x; x.start(a, b, dur);
        Levels prev = a; bool mono = true, bounded = true, flat = true;
        for (int t = 0; t < dur + step; t += step) {
            const Levels& n = x.tick(step);
            for (int i = 0; i < ProfileCrossfade::kCount; ++i) {
                if (b[(size_t)i] >= a[(size_t)i] ? n[(size_t)i] < prev[(size_t)i] : n[(size_t)i] > prev[(size_t)i]) mono = false;
                if (n[(size_t)i] < std::min(a[(size_t)i], b[(size_t)i]) || n[(size_t)i] > std::max(a[(size_t)i], b[(size_t)i])) bounded = false;
            }
            if (n[2] != 37) flat = false;
            prev = n;
        }
        XCHK(mono, "levels not monotonic"); XCHK(bounded, "level left its endpoints"); XCHK(flat, "unchanged channel moved");
    }
    // it is a fade, not a jump: halfway is strictly between
    {
        ProfileCrossfade x; x.start(fill(0), fill(100), dur);
        x.tick(dur / 2);
        XCHK(x.current()[0] > 30 && x.current()[0] < 70 && !x.done(), "midpoint %d", x.current()[0]);
    }
    // duration 0 (and negative) is a jump
    for (int d : {0, -5}) {
        ProfileCrossfade x; x.start(fill(5), fill(80), d);
        XCHK(x.done() && x.current() == fill(80), "duration %d must jump", d);
        XCHK(x.tick(step) == fill(80), "tick after jump stays new");
    }
    // retarget during a fade starts from the current levels (no snap back)
    {
        ProfileCrossfade x; x.start(fill(0), fill(100), dur);
        x.tick(dur / 2);
        const Levels mid = x.current();
        x.retarget(fill(20), dur);
        XCHK(x.current() == mid && !x.done(), "retarget snapped (%d vs %d)", x.current()[0], mid[0]);
        x.tick(0);
        XCHK(x.current() == mid, "tick(0) after retarget moved");
        int t = 0; while (!x.done() && t < 10 * dur) { x.tick(step); t += step; }
        XCHK(x.current() == fill(20), "retarget end exact");
    }
    // a big dt overshoot clamps to the end; negative dt never goes backward
    {
        ProfileCrossfade x; x.start(fill(0), fill(100), dur);
        x.tick(-50); XCHK(x.current() == fill(0), "negative dt moved");
        x.tick(100000); XCHK(x.done() && x.current() == fill(100), "overshoot not clamped");
    }
    // every channel and bus fades, not only cell 0; each cell reaches its own target
    {
        Levels a{}, b{};
        for (int i = 0; i < ProfileCrossfade::kCount; ++i) { a[(size_t)i] = (i * 7) % 101; b[(size_t)i] = 100 - (i * 13) % 101; }
        ProfileCrossfade x; x.start(a, b, dur);
        x.tick(dur / 2);
        bool allBetween = true, someMoved = false;
        for (int i = 0; i < ProfileCrossfade::kCount; ++i) {
            const int lo = std::min(a[(size_t)i], b[(size_t)i]), hi = std::max(a[(size_t)i], b[(size_t)i]), n = x.current()[(size_t)i];
            if (n < lo || n > hi) allBetween = false;
            if (a[(size_t)i] != b[(size_t)i] && n != a[(size_t)i] && n != b[(size_t)i]) someMoved = true;
        }
        XCHK(allBetween, "a cell left its endpoints at midpoint"); XCHK(someMoved, "no cell is mid-fade at midpoint");
        int t = 0; while (!x.done() && t < 10 * dur) { x.tick(step); t += step; }
        XCHK(x.current() == b, "not every cell reached its own target");
    }
    // huge dt after some progress must not overflow
    {
        ProfileCrossfade x; x.start(fill(0), fill(100), dur);
        x.tick(100);
        x.tick(2147483647);
        XCHK(x.done() && x.current() == fill(100), "INT_MAX dt overflowed");
    }
    std::printf("RESULT: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
#undef XCHK
}
