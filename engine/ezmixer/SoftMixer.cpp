// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoftMixer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace ez::softmix {
namespace {

static_assert(std::atomic<float>::is_always_lock_free && std::atomic<bool>::is_always_lock_free &&
              std::atomic<int>::is_always_lock_free && std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(sizeof(float) == sizeof(std::uint32_t));

// Integer test, so a fast-math build cannot remove it. False for NaN, infinity and anything beyond +/-1e6.
bool usable(float sample) noexcept {
    std::uint32_t bits;
    std::memcpy(&bits, &sample, sizeof bits);
    return (bits & 0x7fffffffu) <= 0x49742400u; // 1e6f
}

// Counters have one writer each, so a plain load and store is enough.
void add(std::atomic<std::uint64_t>& counter, std::uint64_t amount) noexcept {
    counter.store(counter.load(std::memory_order_relaxed) + amount, std::memory_order_relaxed);
}

// Windowed-sinc interpolator, 32 taps. Row 0 is exactly the input sample, so no shift means no change.
class Interpolator {
public:
    static constexpr int taps = 32, before = 15, after = 16, phases = 256;
    Interpolator() : table(std::size_t((phases + 1) * taps)) {
        for (int phase = 0; phase <= phases; ++phase) {
            std::array<double, taps> row{};
            double sum = 0;
            for (int tap = 0; tap < taps; ++tap) {
                const double x = tap - before - double(phase) / phases;
                row[std::size_t(tap)] = sinc(x) * kaiser(x / after);
                sum += row[std::size_t(tap)];
            }
            for (int tap = 0; tap < taps; ++tap)
                table[std::size_t(phase * taps + tap)] = float(row[std::size_t(tap)] / sum);
        }
        for (const int phase : {0, phases}) for (int tap = 0; tap < taps; ++tap)
            table[std::size_t(phase * taps + tap)] = tap == before + phase / phases ? 1.f : 0.f;
    }
    void coefficients(double fraction, std::array<float, taps>& out) const noexcept {
        const double place = fraction * phases;
        const int phase = std::min(int(place), phases - 1);
        const float blend = float(place - phase);
        const float* low = table.data() + phase * taps;
        const float* high = low + taps;
        for (int tap = 0; tap < taps; ++tap) out[std::size_t(tap)] = low[tap] + blend * (high[tap] - low[tap]);
    }

private:
    static constexpr double pi = 3.14159265358979323846;
    static double sinc(double x) { return std::abs(x) < 1e-9 ? 1.0 : std::sin(pi * x) / (pi * x); }
    static double bessel(double x) {
        double sum = 1, term = 1;
        for (int k = 1; k < 40; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); sum += term; }
        return sum;
    }
    static double kaiser(double x) {
        constexpr double beta = 8;
        return std::abs(x) > 1 ? 0.0 : bessel(beta * std::sqrt(1 - x * x)) / bessel(beta);
    }
    std::vector<float> table;
};

// Linear ramp that ends on the exact target.
struct Ramp {
    float value = 0.f, target = 0.f, step = 0.f;
    int left = 0;
    void aim(float next) noexcept {
        if (next == target) return;
        target = next;
        left = gainRampFrames;
        step = (target - value) / float(gainRampFrames);
    }
    float next() noexcept {
        if (left > 0) value = --left == 0 ? target : value + step;
        return value;
    }
    bool isSilent() const noexcept { return left == 0 && value == 0.f; }
};

int deadBand(int packetFrames) noexcept { return std::max(16, packetFrames / 32); }

// One input: a ring with one writer (push) and one reader (process), and the reader's clock.
class Input {
public:
    Input(const InputConfig& settings, const Interpolator& shape)
        : config(settings), interpolator(shape),
          reserve(SoftMixer::reserveFrames(settings)), lookahead(settings.ownClock ? Interpolator::after : 0) {
        // The queue can pass the start level by one block and one packet before the output side sees it.
        const auto needed = std::uint64_t(limit(maxFrames) + maxFrames + settings.packetFrames + Interpolator::taps);
        while (capacity < needed) capacity *= 2;
        ring.resize(std::size_t(capacity * 2));
    }

    void reset() noexcept {
        std::fill_n(ring.data(), origin * 2, 0.f);
        written.store(origin, std::memory_order_relaxed);
        released.store(origin - Interpolator::before, std::memory_order_relaxed);
        gaps.store(0, std::memory_order_relaxed);
        dropped.store(0, std::memory_order_relaxed);
        badSamples.store(0, std::memory_order_relaxed);
        starvations.store(0, std::memory_order_relaxed);
        resyncs.store(0, std::memory_order_relaxed);
        queuedFrames.store(0, std::memory_order_relaxed);
        ratePpm.store(0, std::memory_order_relaxed);
        isPlaying.store(false, std::memory_order_relaxed);
        playing = false;
        end = origin;
        gapsSeen = 0;
        moveTo(origin);
        rate = 1.0;
        firstFilter = level = normalLevel = 0.0;
        fadeLeft = 0;
        last = fadeFrom = {};
        ramps = {};
        for (auto& setting : gain) setting.store(0, std::memory_order_relaxed);
        for (auto& setting : muted) setting.store(false, std::memory_order_relaxed);
    }

    // Capture thread.
    bool push(const float* stereo, int frames) noexcept {
        const auto at = written.load(std::memory_order_relaxed);
        const auto used = at - released.load(std::memory_order_acquire);
        if (std::uint64_t(frames) > capacity - used) {
            add(dropped, std::uint64_t(frames));
            gaps.store(gaps.load(std::memory_order_relaxed) + 1, std::memory_order_release);
            return false;
        }
        std::uint64_t bad = 0;
        for (int i = 0; i < frames; ++i) {
            float* slot = frame(at + std::uint64_t(i));
            for (int channel = 0; channel < 2; ++channel) {
                const float sample = stereo[i * 2 + channel];
                const bool good = usable(sample);
                slot[channel] = good ? sample : 0.f;
                bad += !good;
            }
        }
        if (bad) add(badSamples, bad);
        written.store(at + std::uint64_t(frames), std::memory_order_release);
        return true;
    }

    // Output thread: once for each process() call, then render() for each part of the block.
    void begin(int frames, int largestBlock) noexcept {
        // Read the gap count first: everything before the gap is then inside `end`.
        const auto gap = gaps.load(std::memory_order_acquire);
        end = written.load(std::memory_order_acquire);
        if (gap != gapsSeen) {
            gapsSeen = gap;
            resync(end);
            playing = false;
        }
        if (playing && end - read > std::uint64_t(limit(largestBlock)))
            resync(end - std::uint64_t(reserve + largestBlock));
        const int needed = config.ownClock ? reserve + largestBlock : frames;
        if (!playing && end - read >= std::uint64_t(needed)) {
            if (config.ownClock) moveTo(end - std::uint64_t(needed));
            playing = true;
            startFade();
        }
        const auto queued = int(std::min<std::uint64_t>(end - read, capacity));
        rate = playing && config.ownClock ? chooseRate(queued, frames, largestBlock) : 1.0;
        queuedFrames.store(queued, std::memory_order_relaxed);
        ratePpm.store(float((rate - 1.0) * 1e6), std::memory_order_relaxed);
    }

    void render(float* out, int frames) noexcept {
        for (int i = 0; i < frames; ++i) {
            if (playing && end - read <= std::uint64_t(lookahead)) {
                add(starvations, 1);
                playing = false;
                moveTo(end);
                startFade();
            }
            std::array<float, 2> sample{};
            if (playing) take(sample);
            if (fadeLeft > 0) {
                const float weight = float(--fadeLeft) / float(edgeFadeFrames);
                for (std::size_t c = 0; c < 2; ++c) sample[c] = weight * fadeFrom[c] + (1.f - weight) * sample[c];
            }
            last = sample;
            out[i * 2] = sample[0];
            out[i * 2 + 1] = sample[1];
        }
    }

    void finish() noexcept {
        // The interpolator still reads the frames just before `read`.
        released.store(read - std::uint64_t(Interpolator::before), std::memory_order_release);
        isPlaying.store(playing, std::memory_order_relaxed);
    }

    InputStats stats() const noexcept {
        InputStats out;
        out.starvations = starvations.load(std::memory_order_relaxed);
        out.resyncs = resyncs.load(std::memory_order_relaxed);
        out.droppedFrames = dropped.load(std::memory_order_relaxed);
        out.badSamples = badSamples.load(std::memory_order_relaxed);
        out.queuedFrames = queuedFrames.load(std::memory_order_relaxed);
        out.ratePpm = ratePpm.load(std::memory_order_relaxed);
        out.playing = isPlaying.load(std::memory_order_relaxed);
        return out;
    }

    std::array<std::atomic<float>, busCount> gain{};
    std::array<std::atomic<bool>, busCount> muted{};
    std::array<Ramp, busCount> ramps{};   // output thread

private:
    static constexpr std::uint64_t origin = Interpolator::taps;   // room for the history before the first frame

    float* frame(std::uint64_t at) noexcept { return ring.data() + (at & (capacity - 1)) * 2; }

    // Above this queue the delay is no longer useful: skip old audio.
    int limit(int largestBlock) const noexcept {
        return reserve + largestBlock + 2 * config.packetFrames + sampleRate / 50;
    }

    void startFade() noexcept {
        fadeFrom = last;
        fadeLeft = edgeFadeFrames;
    }
    void moveTo(std::uint64_t at) noexcept {
        read = at;
        fraction = 0.0;
        measured = 0;
        levelSum = weightSum = 0.0;
    }
    void resync(std::uint64_t at) noexcept {
        add(resyncs, 1);
        moveTo(at);
        startFade();
    }

    // Packets make the queue jump, and the jumps can beat with the block size. So the first two seconds
    // (more for blocks above 2000 frames) run at rate 1 and find the normal level with a Hann-weighted mean. After that the rate follows the level through two filters.
    // Inside the dead band the rate is exactly 1.
    double chooseRate(int queued, int frames, int largestBlock) noexcept {
        const int measureFrames = std::max(2 * sampleRate, 48 * largestBlock);
        if (measured < measureFrames) {
            const double place = std::sin(3.14159265358979323846 * std::min(1.0, (measured + frames * 0.5) / measureFrames));
            const double weight = place * place * frames;
            measured += frames;
            levelSum += queued * weight;
            weightSum += weight;
            normalLevel = level = firstFilter = levelSum / weightSum;
            return 1.0;
        }
        const double follow = std::min(1.0, frames / (0.5 * sampleRate));
        firstFilter += (queued - firstFilter) * follow;
        level += (firstFilter - level) * follow;
        const double error = level - normalLevel;
        const double excess = std::max(0.0, std::abs(error) - std::max(deadBand(config.packetFrames), largestBlock / 64));
        constexpr double perFrame = 200e-6 / 24, most = 1000e-6;   // 200 ppm moves the queue 24 frames past the band
        return 1.0 + std::copysign(std::min(most, excess * perFrame), error);
    }

    void take(std::array<float, 2>& sample) noexcept {
        if (fraction == 0.0) {
            const float* exact = frame(read);
            sample = {exact[0], exact[1]};
        } else {
            std::array<float, Interpolator::taps> weights;
            interpolator.coefficients(fraction, weights);
            for (int tap = 0; tap < Interpolator::taps; ++tap) {
                const float* from = frame(read - std::uint64_t(Interpolator::before) + std::uint64_t(tap));
                sample[0] += weights[std::size_t(tap)] * from[0];
                sample[1] += weights[std::size_t(tap)] * from[1];
            }
        }
        fraction += rate;
        const auto whole = std::uint64_t(fraction);
        read += whole;
        fraction -= double(whole);
    }

    const InputConfig config;
    const Interpolator& interpolator;
    const int reserve, lookahead;
    std::uint64_t capacity = 1024;
    std::vector<float> ring;

    // Written by the capture thread.
    alignas(64) std::atomic<std::uint64_t> written{origin};
    std::atomic<std::uint64_t> gaps{0}, dropped{0}, badSamples{0};

    // Written by the output thread.
    alignas(64) std::atomic<std::uint64_t> released{origin - Interpolator::before};
    std::atomic<std::uint64_t> starvations{0}, resyncs{0};
    std::atomic<int> queuedFrames{0};
    std::atomic<float> ratePpm{0.f};
    std::atomic<bool> isPlaying{false};
    std::uint64_t read = origin, end = origin, gapsSeen = 0;
    double fraction = 0.0, rate = 1.0, firstFilter = 0.0, level = 0.0, normalLevel = 0.0, levelSum = 0.0, weightSum = 0.0;
    int measured = 0, fadeLeft = 0;
    bool playing = false;
    std::array<float, 2> last{}, fadeFrom{};
};

bool validInput(int input) noexcept { return input >= 0 && input < maxInputs; }
bool validBus(Bus bus) noexcept { return int(bus) >= 0 && int(bus) < busCount; }
bool validGain(float gain) noexcept { return usable(gain) && gain >= 0.f && gain <= maxGain; }

} // namespace

struct SoftMixer::Impl {
    explicit Impl(const Config& config) : largestBlock(config.outputFrames) {
        for (std::size_t i = 0; i < inputs.size(); ++i)
            inputs[i] = std::make_unique<Input>(config.inputs[i], interpolator);
        for (std::size_t b = 0; b < masterRamps.size(); ++b) {
            master[b].store(1.f);
            masterRamps[b].value = masterRamps[b].target = 1.f;
        }
    }

    void mixPart(const std::array<float*, busCount>& out, int offset, int frames) noexcept {
        for (auto& input : inputs) {
            input->render(scratch.data(), frames);
            for (std::size_t b = 0; b < out.size(); ++b) {
                Ramp ramp = input->ramps[b];
                if (ramp.isSilent()) continue;
                float* to = out[b] + offset * 2;
                for (int i = 0; i < frames; ++i) {
                    const float gain = ramp.next();
                    to[i * 2] += scratch[std::size_t(i * 2)] * gain;
                    to[i * 2 + 1] += scratch[std::size_t(i * 2 + 1)] * gain;
                }
                input->ramps[b] = ramp;
            }
        }
    }

    static constexpr int partFrames = 256;
    const Interpolator interpolator;
    std::array<std::unique_ptr<Input>, maxInputs> inputs;
    std::array<std::atomic<float>, busCount> master{};
    std::array<std::atomic<std::uint64_t>, busCount> overs{};
    // Output thread.
    std::array<Ramp, busCount> masterRamps{};
    std::array<float, std::size_t(partFrames) * 2> scratch{};
    int largestBlock;
};

SoftMixer::SoftMixer(const Config& config) {
    bool valid = config.outputFrames >= 0 && config.outputFrames <= maxFrames;
    for (const auto& input : config.inputs) valid = valid && input.packetFrames >= 1 && input.packetFrames <= maxFrames;
    if (!valid) throw std::invalid_argument("SoftMixer: frame counts must be 1 to 4096");
    impl = std::make_unique<Impl>(config);
}
SoftMixer::~SoftMixer() = default;

int SoftMixer::reserveFrames(const InputConfig& input) noexcept {
    // One whole packet, the drift dead band, 4 ms for late packets and drift, and the interpolator's look-ahead.
    return input.ownClock ? input.packetFrames + deadBand(input.packetFrames) + 192 + Interpolator::after : 0;
}

bool SoftMixer::setGain(int input, Bus bus, float linear) noexcept {
    if (!validInput(input) || !validBus(bus) || !validGain(linear)) return false;
    impl->inputs[std::size_t(input)]->gain[std::size_t(bus)].store(linear, std::memory_order_relaxed);
    return true;
}

bool SoftMixer::setMute(int input, Bus bus, bool muted) noexcept {
    if (!validInput(input) || !validBus(bus)) return false;
    impl->inputs[std::size_t(input)]->muted[std::size_t(bus)].store(muted, std::memory_order_relaxed);
    return true;
}

bool SoftMixer::setMaster(Bus bus, float linear) noexcept {
    if (!validBus(bus) || !validGain(linear)) return false;
    impl->master[std::size_t(bus)].store(linear, std::memory_order_relaxed);
    return true;
}

bool SoftMixer::resetInput(int input) noexcept {
    if (!validInput(input)) return false;
    impl->inputs[std::size_t(input)]->reset();
    return true;
}

bool SoftMixer::push(int input, const float* stereo, int frames) noexcept {
    if (!validInput(input) || !stereo || frames < 0) return false;
    return impl->inputs[std::size_t(input)]->push(stereo, frames);
}

bool SoftMixer::process(float* personal, float* audience, int frames) noexcept {
    if (!personal || !audience || frames <= 0) return false;
    const std::array<float*, busCount> out{personal, audience};
    for (float* bus : out) std::fill_n(bus, std::size_t(frames) * 2, 0.f);
    if (frames > maxFrames) return false;

    impl->largestBlock = std::max(impl->largestBlock, frames);
    for (auto& input : impl->inputs) {
        input->begin(frames, impl->largestBlock);
        for (std::size_t b = 0; b < out.size(); ++b) {
            const bool muted = input->muted[b].load(std::memory_order_relaxed);
            input->ramps[b].aim(muted ? 0.f : input->gain[b].load(std::memory_order_relaxed));
        }
    }
    for (int offset = 0; offset < frames; offset += Impl::partFrames)
        impl->mixPart(out, offset, std::min(Impl::partFrames, frames - offset));
    for (auto& input : impl->inputs) input->finish();

    for (std::size_t b = 0; b < out.size(); ++b) {
        Ramp& ramp = impl->masterRamps[b];
        ramp.aim(impl->master[b].load(std::memory_order_relaxed));
        std::uint64_t over = 0;
        for (int i = 0; i < frames; ++i) {
            const float gain = ramp.next();
            for (int c = 0; c < 2; ++c) {
                float& sample = out[b][i * 2 + c];
                sample *= gain;
                over += std::abs(sample) > 1.f;
            }
        }
        if (over) add(impl->overs[b], over);
    }
    return true;
}

InputStats SoftMixer::stats(int input) const noexcept {
    return validInput(input) ? impl->inputs[std::size_t(input)]->stats() : InputStats{};
}

std::uint64_t SoftMixer::overFullScaleSamples(Bus bus) const noexcept {
    return validBus(bus) ? impl->overs[std::size_t(bus)].load(std::memory_order_relaxed) : 0;
}

} // namespace ez::softmix
