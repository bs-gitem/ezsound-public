// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <JuceHeader.h>
#include "MeterModel.h"
#include "SessionChannelVolume.h"
#include "EZLiveMix.h"
#include "../EZEdition.h"
#include <array>
#include <chrono>
#include <memory>
#include <mutex>

namespace ezmix {
// The render producer uses these atomics and never enters the scalar mailbox mutex.
static_assert(std::atomic<float>::is_always_lock_free &&
              std::atomic<uint64_t>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free,
              "The render meter requires lock-free atomics.");

enum class MeterSignal : uint8_t { strip, listeningA, listeningB, audience };
enum class MeterSource : uint8_t { stripTap, renderTap, endpoint, session };
struct MeterKey {
    MeterSignal signal{};
    uint8_t stripIndex{};
    uint64_t generation{};
    juce::String endpointId;
};
struct MeterObservation {
    uint8_t slot{}, modelLaneCount{};
    uint64_t generation{}, observedAtNs{};
    MeterSource source{};
    float peak[2]{};
    double sumSquares[2]{};
    uint32_t sampleCount{};
    bool available{};
    bool noApp{};   // session source: no app is on the channel, which is not a failed read
};
struct StripMeterInput { bool valid{}; std::array<MeterReading, 2> lanes{}; };
struct MeterFrameLane { float peakDb{kMeterFloorDb}, holdDb{kMeterFloorDb}; bool present{}, clip{}; };
struct MeterFrameEntry {
    MeterKey key;
    MeterSource source{};
    std::array<MeterFrameLane, 2> lanes{};
    bool available{}, stale{};
    bool noApp{};
};
inline constexpr size_t kEzs041MeterSlots = 11;
struct MeterFrame {
    uint64_t sampledAtNs{};
    std::array<MeterFrameEntry, kEzs041MeterSlots> entries{};
};

inline uint64_t meterClockNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// One mixer channel's session reading as a meter observation.
inline MeterObservation sessionObservation(uint8_t slot, uint64_t generation, uint64_t now, const SessionLevel& level) {
    MeterObservation out{};
    out.slot = slot;
    out.generation = generation;
    out.observedAtNs = now;
    out.source = MeterSource::session;
    out.modelLaneCount = 2;
    out.available = level.peak.has_value();
    out.noApp = !level.hasApp;
    if (level.peak) { out.peak[0] = level.peak->left; out.peak[1] = level.peak->right; }
    return out;
}
// The preview path holds one number for each channel, so both sides show it.
inline SessionChannelLevels levelsFrom(const SessionChannelPeaks& peaks) {
    SessionChannelLevels out{};
    for (size_t i = 0; i < out.size(); ++i)
        if (peaks[i]) out[i] = {true, StereoPeak{*peaks[i], *peaks[i]}};
    return out;
}

class MeterFeed {
public:
    static constexpr uint64_t expiryNs = 250000000;

    // This bank's event writer is retired before changing its key.
    void bind(uint8_t slot, const MeterKey& key) {
        if (slot >= kEzs041MeterSlots) return;
        auto& state = (*slots)[slot];
        state.key = key;
        state.acceptedAfter=0;
        state.tap.reset();
        state.tapAt.store(0);
        state.tapResumeAt.store(0);
        state.appliedResume=0;
        state.fallback.reset();
        state.scalar = {};
        state.consumedAt = 0;
        current.entries[slot] = {};
        current.entries[slot].key = key;
    }

    void publishBlock(const MeterObservation& block) noexcept {
        if (block.slot >= kEzs041MeterSlots || !block.available || block.source != MeterSource::renderTap
            || block.modelLaneCount != 2 || !block.sampleCount) return;
        auto& state = (*slots)[block.slot];
        if (state.key.generation != block.generation) return;
        const auto previous=state.tapAt.load(std::memory_order_relaxed);
        if (!previous || block.observedAtNs-previous>=expiryNs)
            state.tapResumeAt.store(block.observedAtNs,std::memory_order_release);
        for (int lane = 0; lane < 2; ++lane)
            state.tap.feedStats(lane, block.peak[lane], block.sumSquares[lane], block.sampleCount);
        state.tapAt.store(block.observedAtNs,std::memory_order_release);
    }

    void publishObservation(const MeterObservation& observation) {
        if (observation.slot >= kEzs041MeterSlots || observation.modelLaneCount < 1 || observation.modelLaneCount > 2
            || (observation.source != MeterSource::endpoint && observation.source != MeterSource::session)) return;
        std::lock_guard<std::mutex> lock(mailboxMutex);
        auto& latest = mailbox[observation.slot];
        if (observation.generation > latest.generation ||
            (observation.generation == latest.generation && observation.observedAtNs >= latest.observedAtNs))
            latest = observation;
    }

    void tick(uint64_t monotonicNs, const std::array<StripMeterInput, 8>& strips) {
        const auto elapsed = current.sampledAtNs && monotonicNs >= current.sampledAtNs
            ? float(monotonicNs - current.sampledAtNs) * 1.e-9f : 0.f;
        current.sampledAtNs = monotonicNs;
        std::array<MeterObservation,kEzs041MeterSlots> observations;
        {
            std::lock_guard<std::mutex> lock(mailboxMutex);
            observations = mailbox;
        }
        for (size_t i = 0; i < kEzs041MeterSlots; ++i) {
            auto& state = (*slots)[i];
            auto& entry = current.entries[i];
            const auto previousSource = entry.source;
            const bool wasStale=entry.stale;
            const bool wasAvailable=entry.available;
            entry = {};
            entry.key = state.key;
            const auto& obs = observations[i];
            if (obs.generation == state.key.generation && obs.observedAtNs > state.consumedAt) {
                const bool resumed = !state.scalar.available || state.scalar.source != obs.source ||
                    obs.observedAtNs - state.scalar.observedAtNs >= expiryNs;
                if (resumed) state.fallback.reset();
                state.scalar = obs;
                state.consumedAt = obs.observedAtNs;
                if (obs.available && fresh(obs.observedAtNs,monotonicNs))
                    for (int lane = 0; lane < obs.modelLaneCount; ++lane)
                        state.fallback.feedStats(lane,obs.peak[lane],0.,1);
            }
            state.fallback.tick(elapsed);
            const auto resumeAt=state.tapResumeAt.load(std::memory_order_acquire);
            if (resumeAt>state.appliedResume) {
                state.tap.resetDisplay();
                state.appliedResume=resumeAt;
            }
            state.tap.tick(elapsed);
            const auto tapAt = state.tapAt.load(std::memory_order_acquire);
            if (i < strips.size() && strips[i].valid) {
                entry.source = MeterSource::stripTap;
                entry.available = true;
                for (size_t lane = 0; lane < 2; ++lane)
                    entry.lanes[lane] = project(strips[i].lanes[lane],true);
            } else if (tapAt>state.acceptedAfter && fresh(tapAt,monotonicNs)) {
                entry.source = MeterSource::renderTap;
                entry.available = true;
                for (int lane = 0; lane < 2; ++lane)
                    entry.lanes[size_t(lane)] = project(state.tap.read(lane),true);
            } else if (state.scalar.available && state.scalar.observedAtNs>state.acceptedAfter && fresh(state.scalar.observedAtNs,monotonicNs)) {
                entry.source = state.scalar.source;
                entry.available = true;
                for (int lane = 0; lane < state.scalar.modelLaneCount; ++lane)
                    entry.lanes[size_t(lane)] = project(state.fallback.read(lane),false);
            } else {
                entry.stale = (wasAvailable && previousSource==MeterSource::stripTap) || wasStale || expired(tapAt,monotonicNs) ||
                    (state.scalar.available && expired(state.scalar.observedAtNs,monotonicNs));
            }
            entry.noApp = !entry.available && state.scalar.noApp && fresh(state.scalar.observedAtNs,monotonicNs);
            // A hidden source cannot carry its clip latch across a source-kind change.
            if (previousSource == MeterSource::renderTap && entry.source != previousSource)
                for (int lane = 0; lane < 2; ++lane) state.tap.clearClip(lane);
        }
    }

    void clearClip(uint8_t slot,int lane) noexcept {
        if (slot < kEzs041MeterSlots) (*slots)[slot].tap.clearClip(lane);
    }
    void invalidateReading(uint8_t slot,uint64_t now) noexcept {
        if (slot>=kEzs041MeterSlots) return;
        auto& state=(*slots)[slot];
        state.acceptedAfter=now;
        state.tap.tick(0.f);
        state.tap.resetDisplay();
        state.fallback.reset();
        auto& entry=current.entries[slot];
        entry={};
        entry.key=state.key;
    }
    const MeterFrame& frame() const noexcept { return current; }
private:
    static bool fresh(uint64_t stamp,uint64_t now) noexcept {
        return stamp && (stamp > now || now - stamp < expiryNs);
    }
    static bool expired(uint64_t stamp,uint64_t now) noexcept { return stamp && !fresh(stamp,now); }
    static MeterFrameLane project(MeterReading reading,bool sampleLane) noexcept {
        // A sample lane latches a clip until the user clears it. A Windows peak shows it while the 1 s hold is at full scale.
        return {reading.peakDb,reading.holdDb,true,sampleLane ? reading.clip : reading.holdDb >= 0.f};
    }

    struct Slot {
        MeterKey key;
        MeterModel tap, fallback;
        std::atomic<uint64_t> tapAt{0}, tapResumeAt{0};
        uint64_t appliedResume{}, acceptedAfter{};
        MeterObservation scalar;
        uint64_t consumedAt{};
    };
    // The slot state is large (a MeterModel pair for each slot). It lives on the heap so a Console stays small.
    std::unique_ptr<std::array<Slot,kEzs041MeterSlots>> slots{std::make_unique<std::array<Slot,kEzs041MeterSlots>>()};
    std::mutex mailboxMutex;
    std::array<MeterObservation,kEzs041MeterSlots> mailbox{};
    MeterFrame current;
};
// Console objects sit on the main stack in the self-check commands. Keep the inline size small.
static_assert(sizeof(MeterFeed) <= 4096, "MeterFeed must keep its slot state on the heap.");
} // namespace ezmix
