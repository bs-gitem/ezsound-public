// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <array>
#include <cstdio>
#include "EZChannelMix.h"
#include "MuteModel.h"
#include "mix/PatchSend.h"

// EZS-005 / runbook H3 gap: proves mute state on every bus of every channel with no hardware, no device and no window.
// Two independent paths must agree:
//   path 1: MuteModel presses on the console matrix, read back through mix::effectiveSendPercent for all 6 mixes;
//   path 2: mix::ChannelMix latches, read back through effectiveGain for its 4 buses.
// `ezSound.exe --mixer mute-check` calls run(); the console's mute-matrix-check calls it too.
namespace ez::mutecheck {
inline bool fail(const char* what, int channel = -1, int bus = -1) {
    std::fprintf(stderr, "FAIL mute-check: %s (channel %d, bus %d)\n", what, channel, bus);
    return false;
}

// Percent that reaches mix `bus` (0 personal, 1 audience, 2 voice chat, 3..5 VOD) for a channel at 100 percent, routed.
inline int sent(const MuteModel::Matrix& matrix, int channel, int bus) {
    return mix::effectiveSendPercent(100, matrix[std::size_t(channel)][std::size_t(bus)], true);
}

inline bool presses() {
    using M = MuteModel;
    for (int channel = 0; channel < 8; ++channel) {
        for (const bool flat : {false, true}) {
            for (const auto action : {M::everywhere, M::audienceOnly, M::personalOnly}) {
                M::Matrix matrix{};
                M model(matrix);
                if (flat) model.setButtonAction(channel, action);
                else model.setKnobAction(channel, action);
                const int expected = action == M::everywhere ? M::everywhereMask
                    : 1 << (action == M::audienceOnly ? M::audience : M::personal);
                const auto press = [&] { return flat ? model.flatPress(channel) : model.knobPress(channel); };
                if (press() != expected) return fail("wrong mute change mask", channel);
                for (int other = 0; other < 8; ++other)
                    for (int bus = 0; bus < 6; ++bus) {
                        const bool silent = other == channel && (expected & (1 << bus)) != 0;
                        if (sent(matrix, other, bus) != (silent ? 0 : 100))
                            return fail("press went to the wrong bus", other, bus);
                    }
                if (press() != expected) return fail("wrong unmute change mask", channel);
                for (int other = 0; other < 8; ++other)
                    for (int bus = 0; bus < 6; ++bus)
                        if (sent(matrix, other, bus) != 100) return fail("second press did not unmute", other, bus);
            }
        }
        // flat button default = Audience only; the knob default = everywhere; mixing them keeps the right state
        M::Matrix matrix{};
        M model(matrix);
        model.flatPress(channel);
        if (model.state(channel) != M::onlyAudience || sent(matrix, channel, M::audience) != 0 || sent(matrix, channel, M::voiceChat) != 100)
            return fail("flat press is not audience only", channel, M::audience);
        model.knobPress(channel);   // from audience-only the knob goes to everywhere
        if (model.state(channel) != M::muteAll) return fail("knob did not reach mute all", channel, -1);
        for (int bus = 0; bus <= 2; ++bus)
            if (sent(matrix, channel, bus) != 0) return fail("mute all left a bus open", channel, bus);
        for (int bus = 3; bus < 6; ++bus)
            if (sent(matrix, channel, bus) != 100) return fail("mute all touched a VOD send", channel, bus);
    }
    return true;
}

inline bool latches() {
    using B = mix::Bus;
    mix::ChannelMix channel;
    for (auto bus : {B::personal, B::audience, B::recording, B::voiceChat})
        if (channel.effectiveGain(bus) != 1.0) return fail("fresh channel is not open", -1, int(bus));
    channel.toggleStream();   // audience mute: Audience only
    if (channel.effectiveGain(B::audience) != 0.0 || channel.effectiveGain(B::personal) != 1.0 ||
        channel.effectiveGain(B::recording) != 1.0 || channel.effectiveGain(B::voiceChat) != 1.0)
        return fail("audience mute reached another bus", -1, int(B::audience));
    channel.toggleEverywhere();   // mute everywhere closes all four buses
    for (auto bus : {B::personal, B::audience, B::recording, B::voiceChat})
        if (channel.effectiveGain(bus) != 0.0) return fail("mute everywhere left a bus open", -1, int(bus));
    channel.toggleStream();       // audience latch off, everywhere still latched
    if (channel.effectiveGain(B::audience) != 0.0) return fail("everywhere latch lost", -1, int(B::audience));
    channel.toggleEverywhere();   // all open again, the saved gains were never changed
    for (auto bus : {B::personal, B::audience, B::recording, B::voiceChat})
        if (channel.effectiveGain(bus) != 1.0) return fail("unmute did not restore the gain", -1, int(bus));
    return true;
}

inline int run() {
    if (!presses() || !latches()) return 2;
    std::puts("PASS mute-check: every bus of all 8 channels, knob and flat actions, VOD untouched, latches independent");
    return 0;
}
}
