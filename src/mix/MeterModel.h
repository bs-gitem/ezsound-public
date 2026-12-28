// MeterModel.h - EZS-025 P11: pure per-channel meter model (peak + RMS + hold + clip).
// Header-only, no JUCE, no allocation. BETTER than reference (queue decision table row 17):
// signal-driven capture in the audio thread, elapsed-time ballistics in the UI thread.
// Fall rate 11.76 dB/s: OBS VolumeMeter peak decay, Gemini return
// research/RETURN-GEMINI-EZ-SOUND-LOOK-2026-12-04.md:168 (source S29, table row "Release").
// Peak hold 1 s: same file:169 (input peak hold, 1 s). Attack: instant, same file:166.
//
// Threads: feed() = audio thread (one writer per channel, lock-free, no allocation).
//          tick()/read = UI thread (one thread). Both sides use atomics only.
#pragma once
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ezmix {

constexpr int   kMeterMaxChannels   = 8;
constexpr float kMeterFloorDb       = -60.0f;
constexpr float kMeterFallDbPerSec  = 11.76f; // Gemini return :168 (OBS S29)
constexpr float kMeterHoldSeconds   = 1.0f;   // Gemini return :169

struct MeterReading {
    float peakDb = kMeterFloorDb;  // instant attack, falls at fallDbPerSec
    float rmsDb  = kMeterFloorDb;  // RMS of samples since the previous tick
    float holdDb = kMeterFloorDb;  // peak-hold marker
    bool  clip   = false;          // latched until clearClip()
};

class MeterModel {
public:
    // ---- audio thread (no locks, no allocation) ----
    // buf: interleaved, channels wide. Channels beyond kMeterMaxChannels are ignored.
    void feed(const float* buf, std::size_t frames, int channels) noexcept {
        const int n = channels < kMeterMaxChannels ? channels : kMeterMaxChannels;
        for (int c = 0; c < n; ++c) {
            float  pk = 0.0f;
            double sq = 0.0;
            for (std::size_t i = 0; i < frames; ++i) {
                const float v = buf[i * (std::size_t)channels + (std::size_t)c];
                const float a = std::fabs(v);
                if (a > pk) pk = a;
                sq += (double)v * (double)v;
            }
            feedChannel(c, pk, sq, frames);
        }
    }
    // Planar / single channel helper.
    void feedMono(int ch, const float* buf, std::size_t frames) noexcept {
        if (ch < 0 || ch >= kMeterMaxChannels) return;
        float pk = 0.0f; double sq = 0.0;
        for (std::size_t i = 0; i < frames; ++i) {
            const float a = std::fabs(buf[i]);
            if (a > pk) pk = a;
            sq += (double)buf[i] * (double)buf[i];
        }
        feedChannel(ch, pk, sq, frames);
    }

    // Both stereo lanes belong to one mixer strip.
    void feedStereo(int ch, const float* buf, std::size_t frames,
                    MeterModel& left, MeterModel& right) noexcept {
        if (ch < 0 || ch >= kMeterMaxChannels || !buf || !frames) return;
        float peaks[2]{};
        double squares[2]{};
        for (std::size_t frame = 0; frame < frames; ++frame) {
            for (int lane = 0; lane < 2; ++lane) {
                const float raw = buf[frame * 2 + lane];
                const float sample = std::isfinite(raw) ? raw : 0.f;
                const float level = std::fabs(sample);
                if (level > peaks[lane]) peaks[lane] = level;
                squares[lane] += static_cast<double>(sample) * sample;
            }
        }
        feedChannel(ch, peaks[0] > peaks[1] ? peaks[0] : peaks[1], squares[0] + squares[1], frames * 2);
        left.feedChannel(ch, peaks[0], squares[0], frames);
        right.feedChannel(ch, peaks[1], squares[1], frames);
    }

    void feedStats(int channel, float peak, double sumSquares, std::size_t frames) noexcept {
        if (channel >= 0 && channel < kMeterMaxChannels && frames)
            feedChannel(channel, peak, sumSquares, frames);
    }

    // Reset on the UI thread once the writer has retired.
    void reset() noexcept {
        for (auto& lane : ch_) {
            lane.peak.store(0.f);
            lane.rms.store(0);
        }
        resetDisplay();
    }
    // Clear old ballistics while leaving any newly submitted samples intact.
    void resetDisplay() noexcept {
        for (int channel=0;channel<kMeterMaxChannels;++channel) resetDisplay(channel);
    }
    void resetDisplay(int channel) noexcept {
        if (channel<0 || channel>=kMeterMaxChannels) return;
        auto& lane=ch_[channel];
        lane.dispPeak = lane.dispRms = lane.dispHold = kMeterFloorDb;
        lane.holdTimer = 0.f;
        lane.pubPeak.store(kMeterFloorDb);
        lane.pubRms.store(kMeterFloorDb);
        lane.pubHold.store(kMeterFloorDb);
        lane.clipLatch.store(false);
    }

    // ---- UI thread ----
    // dtSeconds = elapsed time since last tick. Independent of audio block size.
    void tick(float dtSeconds) noexcept {
        if (!(dtSeconds > 0.0f)) dtSeconds = 0.0f;
        for (int c = 0; c < kMeterMaxChannels; ++c) {
            Chan& s = ch_[c];
            const float  pk = s.peak.exchange(0.0f, std::memory_order_acq_rel);
            const auto total = s.rms.exchange(0, std::memory_order_acq_rel);
            const float sq = unpackSquares(total);
            const auto nn = static_cast<std::uint32_t>(total >> 32);

            const float peakDbNew = toDb(pk);
            const float rmsDbNew  = nn > 0.0 ? toDb((float)std::sqrt(sq / nn)) : kMeterFloorDb;
            const float fall      = fallDbPerSec_ * dtSeconds;

            float p = s.dispPeak;
            p = (peakDbNew >= p) ? peakDbNew : clampFloor(p - fall);
            if (peakDbNew > p) p = peakDbNew;
            s.dispPeak = p;

            float r = s.dispRms;
            r = (rmsDbNew >= r) ? rmsDbNew : clampFloor(r - fall);
            s.dispRms = r;

            // hold marker: new higher peak restarts the hold; after holdSeconds it falls.
            if (peakDbNew >= s.dispHold) {
                s.dispHold  = peakDbNew;
                s.holdTimer = 0.0f;
            } else {
                s.holdTimer += dtSeconds;
                if (s.holdTimer > holdSeconds_) {
                    // only the time past the hold window falls
                    float over = s.holdTimer - holdSeconds_;
                    float dec  = fallDbPerSec_ * (over < dtSeconds ? over : dtSeconds);
                    s.dispHold = clampFloor(s.dispHold - dec);
                    if (s.dispHold < s.dispPeak) s.dispHold = s.dispPeak;
                }
            }
            if (pk >= 1.0f) s.clipLatch.store(true, std::memory_order_release);

            s.pubPeak.store(s.dispPeak, std::memory_order_release);
            s.pubRms.store(s.dispRms, std::memory_order_release);
            s.pubHold.store(s.dispHold, std::memory_order_release);
        }
    }

    // Thread-safe read (any thread).
    MeterReading read(int ch) const noexcept {
        MeterReading m;
        if (ch < 0 || ch >= kMeterMaxChannels) return m;
        const Chan& s = ch_[ch];
        m.peakDb = s.pubPeak.load(std::memory_order_acquire);
        m.rmsDb  = s.pubRms.load(std::memory_order_acquire);
        m.holdDb = s.pubHold.load(std::memory_order_acquire);
        m.clip   = s.clipLatch.load(std::memory_order_acquire);
        return m;
    }
    void clearClip(int ch) noexcept {
        if (ch >= 0 && ch < kMeterMaxChannels) ch_[ch].clipLatch.store(false, std::memory_order_release);
    }
    // Config: set before audio starts (UI thread; plain floats read by tick() only).
    void setFallDbPerSec(float v) noexcept { if (v > 0.0f) fallDbPerSec_ = v; }
    void setHoldSeconds(float v) noexcept  { if (v >= 0.0f) holdSeconds_ = v; }

    static float toDb(float lin) noexcept {
        if (!(lin > 0.0f)) return kMeterFloorDb;      // zero, negative, NaN
        const float d = 20.0f * std::log10(lin);
        if (!(d > kMeterFloorDb)) return kMeterFloorDb; // floor; also catches -inf
        return d;
    }

private:
    static float unpackSquares(std::uint64_t packed) noexcept {
        const auto bits = static_cast<std::uint32_t>(packed);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    static std::uint64_t packRms(float squares, std::uint32_t samples) noexcept {
        std::uint32_t bits;
        std::memcpy(&bits, &squares, sizeof(bits));
        return (std::uint64_t(samples) << 32) | bits;
    }

    static float clampFloor(float d) noexcept { return d < kMeterFloorDb ? kMeterFloorDb : d; }

    void feedChannel(int c, float pk, double sq, std::size_t frames) noexcept {
        if (!std::isfinite(pk)) pk = 0.0f;
        if (!std::isfinite(sq)) sq = 0.0;
        Chan& s = ch_[c];
        float cur = s.peak.load(std::memory_order_relaxed);
        while (pk > cur && !s.peak.compare_exchange_weak(cur, pk, std::memory_order_acq_rel)) {}
        // Publish sample count and energy together so tick cannot split a block.
        auto previous = s.rms.load(std::memory_order_relaxed);
        std::uint64_t next;
        do {
            const auto count = (previous >> 32) + frames;
            next = count <= UINT32_MAX
                ? packRms(static_cast<float>(unpackSquares(previous) + sq), static_cast<std::uint32_t>(count))
                : packRms(static_cast<float>(sq), static_cast<std::uint32_t>(frames));
        } while (!s.rms.compare_exchange_weak(previous, next, std::memory_order_acq_rel));
    }

    struct Chan {
        std::atomic<float>  peak{0.0f};
        std::atomic<std::uint64_t> rms{0};
        std::atomic<float>  pubPeak{kMeterFloorDb}, pubRms{kMeterFloorDb}, pubHold{kMeterFloorDb};
        std::atomic<bool>   clipLatch{false};
        float dispPeak = kMeterFloorDb, dispRms = kMeterFloorDb, dispHold = kMeterFloorDb;
        float holdTimer = 0.0f;
    };
    Chan  ch_[kMeterMaxChannels];
    float fallDbPerSec_ = kMeterFallDbPerSec;
    float holdSeconds_  = kMeterHoldSeconds;
};

} // namespace ezmix
