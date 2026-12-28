// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "EZPublicDspSnapshot.h"
#if defined(_WIN32)
#include "EZEdition.h"
#endif
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>

namespace ez {

struct RelayDspSettings {
    using Band = dsp::Settings::Band;
    std::array<Band, dsp::Settings::maxBands> bands{};
    std::array<float, 5> effects{}; // In DfxDsp setter units.
    int bandCount = 0;
    bool power = false;
    bool eqOn = true;
    float balance = 0;
    float normalization = 0;
    float leveling = 0;
    float masterGain = 0;
    float filterQ = 1;
    int soundPad = -1;
};

enum class RelayDspState { idle, waiting, off, active, engine, restartRequired, unavailable, error };

constexpr bool ownRouteDspCanRender(RelayDspState state)
{
    return state == RelayDspState::waiting || state == RelayDspState::off || state == RelayDspState::active;
}

class RelayDspGate {
public:
    // Wait for an in-flight relay block before the normal engine can start.
    void setNormalEngine(bool running) {
        const auto lock = controlLockIfRelay();
        normalEngine_.store(running);
    }

    bool normalEngine() const { return normalEngine_.load(); }
    std::unique_lock<std::mutex> controlLock() { return std::unique_lock<std::mutex>(mutex_); }
    // The message thread sets this before an own-route worker can claim the relay.
    void setOwnRouteRequested(bool requested) { ownRouteRequested_.store(requested); }
    bool relayWorkPending() const { return ownRouteRequested_.load() || relayOwner_.load(); }
    std::unique_lock<std::mutex> controlLockIfRelay() {
        return relayWorkPending() ? controlLock() : std::unique_lock<std::mutex>();
    }
    auto tryBlock() { return std::unique_lock<std::mutex>(mutex_, std::try_to_lock); }

    // Call while holding controlLock(). A relay owns the block for its whole lifetime.
    bool claimRelay(bool exclusive) {
        if (relayOwner_.load()) return false;
        relayOwner_.store(true);
        if (normalEngine()) {
            relayOwner_.store(false);
            return false;
        }
        exclusiveOwner_ = exclusive;
        return true;
    }
    void releaseRelay() {
        exclusiveOwner_ = false;
        relayOwner_.store(false);
    }
    bool tryStartNormalEngine() {
        if (!relayWorkPending()) {
            normalEngine_.store(true);
            if (!relayWorkPending()) return true;
            normalEngine_.store(false);
        }
        const auto lock = controlLock();
        if (exclusiveOwner_) return false;
        normalEngine_.store(true);
        return true;
    }
    bool exclusiveRelay() {
        const auto lock = controlLock();
        return exclusiveOwner_;
    }

private:
    std::atomic<bool> relayOwner_{false}, ownRouteRequested_{false};
    bool exclusiveOwner_ = false;
    std::mutex mutex_;
    std::atomic<bool> normalEngine_{false};
};

template<class Backend>
class RelayDsp {
public:
    static constexpr int maxFrames = 256;

    // Start and stop belong to the owner thread, outside the worker's lifetime.
    void start(RelayDspGate& gate, int monitorSource, bool dspOutput, bool exclusive = false) {
        gate_ = &gate;
        monitorSource_ = monitorSource;
        dspOutput_ = dspOutput;
        applied_.reset();
        if (monitorSource_ < 0) return;
        if (dspOutput_) {
            state_.store(RelayDspState::engine);
            return;
        }

        const auto lock = gate.controlLock();
        if (gate.normalEngine()) {
            state_.store(RelayDspState::restartRequired);
            return;
        }
        // The legacy worker has no lock for the global band count. Preparing a
        // 31-band relay while it is live could change that count under it.
        if (gate.claimRelay(exclusive)) {
            try { processor_ = Backend::prepare(); }
            catch (...) { processor_.reset(); }
            if (!processor_) gate.releaseRelay();
        }
        state_.store(processor_ ? RelayDspState::waiting : RelayDspState::unavailable);
    }

    void stop() {
        state_.store(RelayDspState::idle);
        if (processor_) {
            const auto lock = gate_->controlLock();
            processor_.reset();
            gate_->releaseRelay();
        }
        gate_ = nullptr;
    }

    void workerExited() { state_.store(RelayDspState::idle); }
    bool directMonitor() const { return monitorSource_ >= 0 && !dspOutput_; }
    void publish(const RelayDspSettings& settings) { exchange_.publish(settings); }

    RelayDspState state() const {
        const auto status = state_.load();
        if (status == RelayDspState::idle) return status;
        return gate_->normalEngine() ? RelayDspState::engine : status;
    }

    Backend* activeProcessor() const {
        return state() == RelayDspState::active ? processor_.get() : nullptr;
    }

    void process(int source, float* stereo, int frames) {
        if (source != monitorSource_ || !processor_ ||
            frames < 1 || frames > maxFrames) return;
        const auto lock = gate_->tryBlock();
        if (!lock || gate_->normalEngine()) {
            return;
        }

        try {
            [[maybe_unused]] const auto bandCount = processor_->useBandCount();
            RelayDspSettings next;
            if (exchange_.take(next)) {
                if (next.bandCount < 1 || next.bandCount > dsp::Settings::maxBands) {
                    applied_.reset();
                    state_.store(RelayDspState::error);
                    return;
                }
                apply(next);
            }
            if (!applied_) return;

            // A failed DSP call may already have overwritten part of its buffer.
            std::array<float, maxFrames * 2> wet;
            const auto bytes = static_cast<std::size_t>(frames) * 2 * sizeof(float);
            std::memcpy(wet.data(), stereo, bytes);
            if (!processor_->process(wet.data(), frames)) {
                state_.store(RelayDspState::error);
                return;
            }
            std::memcpy(stereo, wet.data(), bytes);
            state_.store(applied_->power ? RelayDspState::active : RelayDspState::off);
        } catch (...) {
            applied_.reset();
            state_.store(RelayDspState::error);
        }
    }

private:

    void apply(const RelayDspSettings& next) {
        auto& dsp = *processor_;
        const auto* old = applied_ ? &*applied_ : nullptr;
        const bool layoutChanged = !old || next.bandCount != old->bandCount;
        if (layoutChanged) dsp.setNumBands(next.bandCount);
        if (!old || next.eqOn != old->eqOn) dsp.eqOn(next.eqOn);
        const bool qChanged = !old || next.filterQ != old->filterQ;
        if (qChanged) dsp.setFilterQ(next.filterQ);
        for (int i = 0; i < next.bandCount; ++i) {
            const auto& band = next.bands[i];
            if (layoutChanged || qChanged || band.frequency != old->bands[i].frequency)
                dsp.setEqBandFrequency(i, band.frequency);
            if (layoutChanged || band.gain != old->bands[i].gain)
                dsp.setEqBandBoostCut(i, band.gain);
        }
        for (std::size_t i = 0; i < next.effects.size(); ++i)
            if (!old || next.effects[i] != old->effects[i])
                dsp.setEffect(i, next.effects[i]);
        if (!old || next.balance != old->balance) dsp.setBalance(next.balance);
        if (!old || next.normalization != old->normalization) dsp.setNormalization(next.normalization);
        if (!old || next.leveling != old->leveling) dsp.setVolumeLeveling(next.leveling);
        if (!old || next.masterGain != old->masterGain) dsp.setMasterGain(next.masterGain);
        if (!old || next.soundPad != old->soundPad) dsp.selectSoundPad(next.soundPad);
        if (!old || next.power != old->power) dsp.powerOn(next.power);
        applied_ = next;
    }

    RelayDspGate* gate_ = nullptr;
    dsp::SnapshotExchange<RelayDspSettings> exchange_;
    std::unique_ptr<Backend> processor_;
    std::optional<RelayDspSettings> applied_;
    std::atomic<RelayDspState> state_{RelayDspState::idle};
    int monitorSource_ = -1;
    bool dspOutput_ = false;
};
}

#if defined(_WIN32)
#include "DfxDsp.h"


namespace ez {
class RelayDfxDsp final : public DfxDsp {
    RelayDfxDsp() : DfxDsp(L"ezSoundRelayDSP") {}

public:
    static std::unique_ptr<RelayDfxDsp> prepare() {
        // Personal sizes its SOS allocation at construction. Reserve all bands
        // even if the first snapshot selects a smaller layout.
        auto result = std::unique_ptr<RelayDfxDsp>(new RelayDfxDsp());
        if (!result->useRelaySettings() || result->setSignalFormat(32, 2, 48000, 32) != 0)
            return {};
        return result;
    }

    int useBandCount() const { return 0; }

    void setEffect(std::size_t effect, float value) {
        setEffectValue(static_cast<Effect>(effect), value);
    }

    bool process(float* stereo, int frames) {
        auto* samples = reinterpret_cast<short*>(stereo);
        return processAudio(samples, samples, frames, 0) == 0;
    }
};

using WindowsRelayDsp = RelayDsp<RelayDfxDsp>;
}
#endif
