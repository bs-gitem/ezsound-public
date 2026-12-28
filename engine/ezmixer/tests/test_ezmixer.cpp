// SPDX-License-Identifier: AGPL-3.0-or-later
// Usage: test_ezmixer            run every test
//        test_ezmixer <name>...  run the named tests
//        test_ezmixer --list     print the test names
#include "../SoftMixer.h"
#include "../../ezroute/RenderBuffer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace ez::softmix;

// Count heap use on the calling thread, only while a RealtimeScope is alive.
namespace {
thread_local bool countingHeap = false;
thread_local long heapCalls = 0;
void* countedAlloc(std::size_t size) {
    if (countingHeap) ++heapCalls;
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void countedFree(void* p) noexcept {
    if (countingHeap && p) ++heapCalls;
    std::free(p);
}
struct RealtimeScope {
    RealtimeScope() { heapCalls = 0; countingHeap = true; }
    ~RealtimeScope() { countingHeap = false; }
};
}
void* operator new(std::size_t size) { return countedAlloc(size); }
void* operator new[](std::size_t size) { return countedAlloc(size); }
void operator delete(void* p) noexcept { countedFree(p); }
void operator delete[](void* p) noexcept { countedFree(p); }
void operator delete(void* p, std::size_t) noexcept { countedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { countedFree(p); }

namespace {
int failures = 0;
#define CHECK(condition, ...)                                                      \
    do {                                                                           \
        if (!(condition)) {                                                        \
            ++failures;                                                            \
            std::printf("  FAIL line %d: %s: ", __LINE__, #condition);             \
            std::printf(__VA_ARGS__);                                              \
            std::printf("\n");                                                     \
            return;                                                                \
        }                                                                          \
    } while (false)

constexpr double pi = 3.14159265358979323846;
using Audio = std::vector<float>; // interleaved stereo

Audio noise(std::size_t frames, unsigned seed, float peak = .5f) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> value(-peak, peak);
    Audio out(frames * 2);
    for (auto& sample : out) sample = value(random);
    return out;
}

Config sharedClock() {
    Config config;
    for (auto& input : config.inputs) input.ownClock = false;
    return config;
}

struct Buses { Audio personal, audience; };

// Shared clock: push each block, then process it.
Buses runShared(SoftMixer& mixer, const std::vector<std::pair<int, const Audio*>>& inputs,
                std::size_t frames, int block = 256) {
    Buses out{Audio(frames * 2), Audio(frames * 2)};
    for (std::size_t at = 0; at < frames;) {
        const int n = int(std::min<std::size_t>(std::size_t(block), frames - at));
        for (const auto& [index, audio] : inputs) mixer.push(index, audio->data() + at * 2, n);
        mixer.process(out.personal.data() + at * 2, out.audience.data() + at * 2, n);
        at += std::size_t(n);
    }
    return out;
}

bool same(float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0 || (a == 0.f && b == 0.f); }

// First differing sample from `fromFrame`, or -1.
long firstDifference(const Audio& a, const Audio& b, std::size_t fromFrame, std::size_t toFrame) {
    for (std::size_t i = fromFrame * 2; i < toFrame * 2; ++i) if (!same(a[i], b[i])) return long(i);
    return -1;
}
bool silent(const Audio& a, std::size_t fromFrame, std::size_t toFrame) {
    for (std::size_t i = fromFrame * 2; i < toFrame * 2; ++i) if (a[i] != 0.f) return false;
    return true;
}
float largestStep(const Audio& a, std::size_t fromFrame, std::size_t toFrame) {
    float step = 0.f;
    for (std::size_t i = std::max<std::size_t>(fromFrame, 1) * 2; i < toFrame * 2; ++i)
        step = std::max(step, std::abs(a[i] - a[i - 2]));
    return step;
}
constexpr std::size_t settled = std::size_t(gainRampFrames + edgeFadeFrames);

// A capture device with its own clock: frame i of the source exists at output time i / rate.
struct Source {
    int index;
    double rate;
    int packet;
    std::function<void(std::uint64_t firstFrame, float* stereo, int frames)> make;
    std::uint64_t sent = 0;
    bool running = true;
    Audio scratch{};
    void advanceTo(SoftMixer& mixer, std::uint64_t outputFrame) {
        scratch.resize(std::size_t(packet) * 2);
        while (double(sent + std::uint64_t(packet)) <= double(outputFrame) * rate) {
            if (running) {
                make(sent, scratch.data(), packet);
                mixer.push(index, scratch.data(), packet);
            }
            sent += std::uint64_t(packet);
        }
    }
};
Source sine(int index, double ppm, double hz, float peak, int packet = 480) {
    return {index, 1.0 + ppm * 1e-6, packet, [=](std::uint64_t first, float* out, int n) {
        const double w = 2 * pi * hz / sampleRate;
        for (int i = 0; i < n; ++i) {
            const double t = double(first + std::uint64_t(i));
            out[i * 2] = float(double(peak) * std::sin(w * t));
            out[i * 2 + 1] = float(double(peak) * std::cos(w * t));
        }
    }};
}
Source replay(int index, const Audio& audio, int packet = 480) {
    return {index, 1.0, packet, [&audio](std::uint64_t first, float* out, int n) {
        for (int i = 0; i < n * 2; ++i) {
            const auto at = std::size_t(first) * 2 + std::size_t(i);
            out[i] = at < audio.size() ? audio[at] : 0.f;
        }
    }};
}

// ------------------------------------------------------------------ tests

void unitySharedClock() {
    SoftMixer mixer(sharedClock());
    mixer.setGain(0, Bus::personal, 1.f);
    mixer.setGain(0, Bus::audience, 1.f);
    const auto in = noise(48000, 1);
    const auto out = runShared(mixer, {{0, &in}}, 48000);
    CHECK(firstDifference(in, out.personal, settled, 48000) < 0, "personal differs at sample %ld", firstDifference(in, out.personal, settled, 48000));
    CHECK(firstDifference(in, out.audience, settled, 48000) < 0, "audience differs");
}

// Runs `in` through an own-clock input with no drift. Every output frame must be the exact input, one constant delay later.
void exactOwnClock(const Audio& in, int packet, const std::function<int()>& nextBlock, int outputFrames, bool report) {
    Config config;
    config.inputs[0].packetFrames = packet;
    config.outputFrames = outputFrames;
    SoftMixer mixer(config);
    mixer.setGain(0, Bus::personal, 1.f);
    auto source = replay(0, in, packet);
    const std::size_t frames = in.size() / 2;
    Audio out(frames * 2), other(maxFrames * 2);
    std::uint64_t at = 0;
    long delay = -1;
    int largest = 0;
    while (at < frames) {
        const int n = int(std::min<std::uint64_t>(std::uint64_t(nextBlock()), frames - at));
        largest = std::max(largest, n);
        source.advanceTo(mixer, at);
        mixer.process(out.data() + at * 2, other.data(), n);
        at += std::uint64_t(n);
    }
    const auto stats = mixer.stats(0);
    CHECK(stats.starvations == 0 && stats.resyncs == 0 && stats.droppedFrames == 0, "packet %d block %d: starved %llu resync %llu drop %llu",
          packet, largest, (unsigned long long)stats.starvations, (unsigned long long)stats.resyncs, (unsigned long long)stats.droppedFrames);
    const std::size_t probe = frames - 4096;
    for (std::size_t d = 0; d <= probe && delay < 0; ++d)
        if (out[probe * 2] == in[(probe - d) * 2] && out[probe * 2 + 1] == in[(probe - d) * 2 + 1]) delay = long(d);
    CHECK(delay >= 0, "packet %d block %d: no exact copy of the input found", packet, largest);
    // README: reserve + output block, plus up to one packet that was still being captured.
    const int least = SoftMixer::reserveFrames(config.inputs[0]) + std::max(largest, outputFrames);
    CHECK(delay >= least && delay <= least + packet, "packet %d block %d: delay %ld outside %d..%d", packet, largest, delay, least, least + packet);
    for (std::size_t i = std::size_t(delay) + settled + std::size_t(packet) + std::size_t(largest); i < frames; ++i)
        CHECK(same(out[i * 2], in[(i - std::size_t(delay)) * 2]) && same(out[i * 2 + 1], in[(i - std::size_t(delay)) * 2 + 1]),
              "packet %d block %d: frame %zu is not exact", packet, largest, i);
    if (report) std::printf("  packet %d, block %d: capture to output start %ld frames (%.1f ms), reserve %d\n", packet, largest, delay,
                            double(delay) * 1000 / sampleRate, SoftMixer::reserveFrames(config.inputs[0]));
}

void unityOwnClock() {
    const auto in = noise(48000 * 20, 2);
    for (const auto& [packet, block] : {std::pair{480, 480}, {480, 128}, {480, 512}, {128, 128}, {441, 480}, {480, 1056}})
        exactOwnClock(in, packet, [b = block] { return b; }, 0, true);
}

void mutePerBus() {
    SoftMixer mixer(sharedClock());
    const auto in = noise(8000, 3);
    for (const Bus bus : {Bus::personal, Bus::audience}) mixer.setGain(0, bus, 1.f);
    runShared(mixer, {{0, &in}}, 8000);
    mixer.setMute(0, Bus::audience, true);
    auto out = runShared(mixer, {{0, &in}}, 8000);
    CHECK(silent(out.audience, gainRampFrames, 8000), "audience mute leaves sound");
    CHECK(firstDifference(in, out.personal, 0, 8000) < 0, "audience mute changed personal");
    mixer.setMute(0, Bus::audience, false);
    mixer.setMute(0, Bus::personal, true);
    out = runShared(mixer, {{0, &in}}, 8000);
    CHECK(silent(out.personal, gainRampFrames, 8000), "personal mute leaves sound");
    CHECK(firstDifference(in, out.audience, gainRampFrames, 8000) < 0, "unmute did not bring the kept gain back");
}

void noBusLeak() {
    SoftMixer mixer(sharedClock());
    const auto a = noise(20000, 4, 1.f), b = noise(20000, 5, 1.f);
    mixer.setGain(2, Bus::personal, 1.f);   // only the user hears input 2
    mixer.setGain(6, Bus::audience, 1.f);   // only the stream hears input 6
    const auto out = runShared(mixer, {{2, &a}, {6, &b}}, 20000);
    CHECK(firstDifference(a, out.personal, settled, 20000) < 0, "personal is not input 2 alone");
    CHECK(firstDifference(b, out.audience, settled, 20000) < 0, "audience is not input 6 alone");
    // A send that nobody set stays silent from the first sample.
    SoftMixer untouched(sharedClock());
    const auto quiet = runShared(untouched, {{0, &a}, {7, &b}}, 20000);
    CHECK(silent(quiet.personal, 0, 20000) && silent(quiet.audience, 0, 20000), "a send without a gain made sound");
}

void eightInputs() {
    SoftMixer mixer(sharedClock());
    std::vector<Audio> audio;
    std::vector<std::pair<int, const Audio*>> inputs;
    for (unsigned i = 0; i < 8; ++i) audio.push_back(noise(12000, 10 + i, .1f));
    for (int i = 0; i < 8; ++i) {
        inputs.push_back({i, &audio[std::size_t(i)]});
        mixer.setGain(i, Bus::personal, float(i + 1) / 8.f);
        mixer.setGain(i, Bus::audience, float(8 - i) / 8.f);
    }
    mixer.setMaster(Bus::audience, .5f);
    const auto out = runShared(mixer, inputs, 12000);
    for (std::size_t k = settled * 2; k < 24000; ++k) {
        double personal = 0, audience = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            personal += double(audio[i][k]) * double(i + 1) / 8;
            audience += double(audio[i][k]) * double(8 - i) / 8;
        }
        CHECK(std::abs(personal - double(out.personal[k])) < 1e-6, "personal sum wrong at sample %zu", k);
        CHECK(std::abs(audience * .5 - double(out.audience[k])) < 1e-6, "audience sum or master wrong at sample %zu", k);
    }
}

void gainRamp() {
    SoftMixer mixer(sharedClock());
    const Audio one(20000 * 2, 1.f);
    mixer.setGain(0, Bus::personal, 1.f);
    runShared(mixer, {{0, &one}}, 2000);
    const float limit = 1.f / float(gainRampFrames) * 1.01f;
    mixer.setGain(0, Bus::personal, .25f);
    auto out = runShared(mixer, {{0, &one}}, 2000);
    CHECK(out.personal[0] > 1.f - limit && largestStep(out.personal, 0, 2000) <= limit, "gain steps by %g", double(largestStep(out.personal, 0, 2000)));
    CHECK(out.personal[2 * gainRampFrames] == .25f, "gain did not arrive exactly: %g", double(out.personal[2 * gainRampFrames]));
    mixer.setMute(0, Bus::personal, true);
    out = runShared(mixer, {{0, &one}}, 2000);
    CHECK(largestStep(out.personal, 0, 2000) <= limit && silent(out.personal, gainRampFrames, 2000), "mute steps or leaves sound");
    mixer.setMute(0, Bus::personal, false);
    runShared(mixer, {{0, &one}}, 2000);
    mixer.setMaster(Bus::personal, 4.f);
    out = runShared(mixer, {{0, &one}}, 2000);
    CHECK(largestStep(out.personal, 0, 2000) <= limit, "master steps by %g", double(largestStep(out.personal, 0, 2000)));
    CHECK(out.personal[2 * 1999] == 1.f, "master did not arrive exactly");
}

void clipRule() {
    // Rule: the mixer never clips and never limits. A sum above full scale leaves unchanged and is counted.
    SoftMixer mixer(sharedClock());
    const Audio high(4000 * 2, .75f);
    for (int i = 0; i < 3; ++i) mixer.setGain(i, Bus::personal, 1.f);
    mixer.setGain(0, Bus::audience, 1.f);
    const auto out = runShared(mixer, {{0, &high}, {1, &high}, {2, &high}}, 4000);
    for (std::size_t k = settled * 2; k < 8000; ++k) CHECK(out.personal[k] == 2.25f, "sample %zu is %g, not 2.25", k, double(out.personal[k]));
    std::uint64_t over = 0;
    for (const float sample : out.personal) over += std::abs(sample) > 1.f;
    CHECK(mixer.overFullScaleSamples(Bus::personal) == over && over > 0, "count %llu, expected %llu",
          (unsigned long long)mixer.overFullScaleSamples(Bus::personal), (unsigned long long)over);
    CHECK(mixer.overFullScaleSamples(Bus::audience) == 0, "audience counted samples below full scale");
}

void driftRun(int packet, double ppm, int seconds) {
    SoftMixer mixer;
    const double hz = 997;
    const float peak = .5f;
    mixer.setGain(0, Bus::personal, 1.f);   // fast source
    mixer.setGain(1, Bus::audience, 1.f);   // slow source
    auto fast = sine(0, ppm, hz, peak, packet), slow = sine(1, -ppm, hz, peak, packet);
    const double w = 2 * pi * hz / sampleRate;
    const double bend = double(peak) * w * w * 1.005; // largest second difference of a clean sine
    std::array<double, 4> older{}, old{};
    std::array<double, 2> squares{};
    double worst = 0;
    int lowest = 1 << 30, highest = 0;
    Audio personal(480 * 2), audience(480 * 2);
    const auto blocks = std::uint64_t(seconds) * 100;
    const auto worker = [&](std::uint64_t block) {
        fast.advanceTo(mixer, block * 480);
        slow.advanceTo(mixer, block * 480);
        mixer.process(personal.data(), audience.data(), 480);
    };
    for (std::uint64_t block = 0; block < blocks; ++block) {
        worker(block);
        const bool measure = block >= 20; // after the start fade
        for (std::size_t i = 0; i < 480; ++i) for (std::size_t c = 0; c < 4; ++c) {
            const double now = double((c < 2 ? personal : audience)[i * 2 + c % 2]);
            if (measure) {
                worst = std::max(worst, std::abs(now - 2 * old[c] + older[c]));
                squares[c / 2] += now * now;
            }
            older[c] = old[c];
            old[c] = now;
        }
        if (measure) for (int i = 0; i < 2; ++i) {
            lowest = std::min(lowest, mixer.stats(i).queuedFrames);
            highest = std::max(highest, mixer.stats(i).queuedFrames);
        }
    }
    std::printf("  %d s at +/-%.0f ppm, packet %d: queue %d..%d frames, largest bend %.6f (clean sine %.6f), rate %+.0f/%+.0f ppm at the end\n",
                seconds, ppm, packet, lowest, highest, worst, bend / 1.005, double(mixer.stats(0).ratePpm), double(mixer.stats(1).ratePpm));
    for (int i = 0; i < 2; ++i) {
        const auto stats = mixer.stats(i);
        CHECK(stats.playing && stats.starvations == 0 && stats.resyncs == 0 && stats.droppedFrames == 0, "input %d: starved %llu, resync %llu, dropped %llu",
              i, (unsigned long long)stats.starvations, (unsigned long long)stats.resyncs, (unsigned long long)stats.droppedFrames);
        const double rms = std::sqrt(squares[std::size_t(i)] / (double(blocks - 20) * 960));
        CHECK(std::abs(rms - double(peak) / std::sqrt(2.0)) < 1e-4, "input %d: level %g", i, rms);
    }
    CHECK(worst < bend, "click: bend %g, clean sine %g", worst, bend);
    CHECK(highest < 480 * 5, "queue grew to %d frames", highest);
}

// Packet = block: the drift shows up as one extra or missing packet every 50 s.
void driftTenMinutes() { driftRun(480, 200, 600); }
// Another packet size: the drift shows up smoothly.
void driftTenMinutesOddPacket() { driftRun(441, 200, 600); }
// The limit that README.md states.
void driftLimit() { driftRun(480, 500, 120); driftRun(441, 500, 120); }

void resamplerTreble() {
    // A weak interpolator makes treble pulse while the read position slides between samples.
    SoftMixer mixer;
    mixer.setGain(0, Bus::personal, 1.f);
    auto source = sine(0, 200, 15000, .5f, 441);
    Audio personal(480 * 2), audience(480 * 2);
    double low = 1, high = 0;
    for (std::uint64_t block = 0; block < 3000; ++block) {
        source.advanceTo(mixer, block * 480);
        mixer.process(personal.data(), audience.data(), 480);
        if (block < 20) continue;
        double sum = 0;
        for (const float sample : personal) sum += double(sample) * double(sample);
        low = std::min(low, std::sqrt(sum / 960));
        high = std::max(high, std::sqrt(sum / 960));
    }
    const double pulse = 20 * std::log10(high / low);
    std::printf("  15 kHz at +200 ppm: level moves %.4f dB\n", pulse);
    CHECK(mixer.stats(0).ratePpm != 0.f, "the resampler did not run");
    CHECK(pulse < .02, "15 kHz level moves %g dB", pulse);
}

void starvationAndReturn() {
    const std::size_t frames = 48000 * 6;
    const auto steady = noise(frames, 6);
    const auto run = [&](bool withStarving, SoftMixer& mixer) {
        for (int i = 0; i < 2; ++i) mixer.setGain(i, i == 0 ? Bus::personal : Bus::audience, 1.f);
        auto healthy = replay(1, steady);
        auto starving = sine(0, 0, 440, .5f);
        Buses out{Audio(frames * 2), Audio(frames * 2)};
        for (std::uint64_t at = 0; at < frames; at += 480) {
            healthy.advanceTo(mixer, at);
            starving.running = withStarving && (at < 48000 * 2 || at >= 48000 * 4);
            starving.advanceTo(mixer, at);
            mixer.process(out.personal.data() + at * 2, out.audience.data() + at * 2, 480);
        }
        return out;
    };
    SoftMixer mixer, reference;
    const auto out = run(true, mixer), alone = run(false, reference);
    CHECK(!silent(out.personal, 48000, 48000 * 2), "the input never played");
    CHECK(silent(out.personal, 48000 * 2 + 3000, 48000 * 4), "a starved input is not silent");
    CHECK(!silent(out.personal, 48000 * 4 + 4800, 48000 * 4 + 9600), "the input did not come back");
    CHECK(firstDifference(alone.audience, out.audience, 0, frames) < 0, "the other input changed");
    CHECK(mixer.stats(0).starvations == 1 && mixer.stats(1).starvations == 0, "starvations %llu and %llu",
          (unsigned long long)mixer.stats(0).starvations, (unsigned long long)mixer.stats(1).starvations);
    // A 440 Hz sine at 0.5 moves 0.0288 per frame. The 5 ms edge fade adds at most 1/240 of the level.
    const float step = largestStep(out.personal, 0, frames);
    CHECK(step < .034f, "click of %g at an edge", double(step));
}

void overflowRecovers() {
    // The output stops for 2 s while the capture side keeps running. The buffer is bounded and the delay returns to normal.
    SoftMixer mixer;
    mixer.setGain(0, Bus::personal, 1.f);
    auto source = sine(0, 0, 440, .5f);
    Audio out(48000 * 6 * 2), other(480 * 2);
    std::size_t written = 0;
    for (std::uint64_t at = 0; at < 48000 * 8; at += 480) {
        source.advanceTo(mixer, at);
        if (at >= 48000 * 2 && at < 48000 * 4) continue;
        mixer.process(out.data() + written * 2, other.data(), 480);
        written += 480;
    }
    const auto stats = mixer.stats(0);
    CHECK(stats.droppedFrames > 0 && stats.resyncs == 1, "dropped %llu, resyncs %llu", (unsigned long long)stats.droppedFrames, (unsigned long long)stats.resyncs);
    CHECK(stats.playing && stats.queuedFrames < 480 * 4, "queue is %d frames after the stall", stats.queuedFrames);
    CHECK(largestStep(out, 0, written) < .034f, "click of %g after the stall", double(largestStep(out, 0, written)));
}

void blockSizes() {
    // Shared clock: every size from 1 to 4096, back to back, exact.
    SoftMixer mixer(sharedClock());
    mixer.setGain(0, Bus::personal, 1.f);
    const auto in = noise(65536, 7);
    Audio block(maxFrames * 2), personal(maxFrames * 2 + 2), audience(maxFrames * 2);
    std::size_t at = 0, done = 0;
    for (int n = 1; n <= maxFrames; ++n) {
        for (std::size_t i = 0; i < std::size_t(n) * 2; ++i) block[i] = in[(at + i) % in.size()];
        at += std::size_t(n) * 2;
        personal[std::size_t(n) * 2] = 123.f;
        CHECK(mixer.push(0, block.data(), n) && mixer.process(personal.data(), audience.data(), n), "size %d refused", n);
        CHECK(personal[std::size_t(n) * 2] == 123.f, "size %d wrote past the block", n);
        if (done >= settled) CHECK(firstDifference(block, personal, 0, std::size_t(n)) < 0, "size %d is not exact", n);
        done += std::size_t(n);
    }
    // Own clock, fixed output sizes and packet sizes.
    const auto longer = noise(48000 * 4, 8);
    for (const int n : {1, 2, 3, 7, 16, 64, 127, 256, 441, 480, 1023, 1024, 2048, 4095, 4096})
        for (const int packet : {1, 480, 4096}) exactOwnClock(longer, packet, [n] { return n; }, 0, false);
    // Own clock, a new random output size in every call.
    std::mt19937 random(9);
    std::uniform_int_distribution<int> any(1, maxFrames);
    exactOwnClock(noise(48000 * 20, 9), 480, [&] { return any(random); }, maxFrames, false);
}

void badSamples() {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    const auto good = noise(48000, 11);
    auto bad = noise(48000, 12);
    auto cleaned = bad;
    const std::vector<std::pair<std::size_t, float>> plants{{5000, nan}, {5001, inf}, {9000, -inf}, {9003, 1e30f}, {20001, -nan}, {47999, inf}};
    for (const auto& [at, value] : plants) { bad[at] = value; cleaned[at] = 0.f; }
    for (const bool own : {false, true}) {
        const auto run = [&](const Audio& first) {
            auto mixer = std::make_unique<SoftMixer>(own ? Config{} : sharedClock());
            mixer->setGain(0, Bus::personal, 1.f);
            mixer->setGain(1, Bus::personal, 1.f);
            mixer->setGain(1, Bus::audience, 1.f);
            auto out = runShared(*mixer, {{0, &first}, {1, &good}}, 48000, 480);
            return std::pair{std::move(out), mixer->stats(0).badSamples};
        };
        const auto [dirty, count] = run(bad);
        const auto [clean, none] = run(cleaned);
        for (const float sample : dirty.personal) CHECK(std::isfinite(sample), "a bad sample reached the bus");
        CHECK(firstDifference(clean.personal, dirty.personal, 0, 48000) < 0, "a bad sample changed more than itself");
        CHECK(firstDifference(clean.audience, dirty.audience, 0, 48000) < 0, "a bad input changed the other bus");
        CHECK(count == plants.size() && none == 0, "counted %llu bad samples", (unsigned long long)count);
    }
}

void refusesBadCalls() {
    SoftMixer mixer(sharedClock());
    const float nan = std::numeric_limits<float>::quiet_NaN();
    mixer.setGain(0, Bus::personal, 1.f);
    for (const float value : {nan, -1.f, maxGain * 1.01f, std::numeric_limits<float>::infinity()})
        CHECK(!mixer.setGain(0, Bus::personal, value) && !mixer.setMaster(Bus::personal, value), "accepted gain %g", double(value));
    CHECK(!mixer.setGain(-1, Bus::personal, 1.f) && !mixer.setGain(8, Bus::personal, 1.f) && !mixer.setMute(8, Bus::personal, true), "accepted input");
    CHECK(!mixer.setGain(0, Bus(2), 1.f) && !mixer.setMute(0, Bus(-1), true) && !mixer.setMaster(Bus(2), 1.f), "accepted bus");
    Audio audio((maxFrames + 1) * 2, .5f), a = audio, b = audio;
    CHECK(!mixer.push(8, audio.data(), 1) && !mixer.push(0, nullptr, 1) && !mixer.push(0, audio.data(), -1), "accepted push");
    CHECK(!mixer.process(nullptr, b.data(), 1) && !mixer.process(a.data(), b.data(), 0), "accepted process");
    CHECK(!mixer.process(a.data(), b.data(), maxFrames + 1) && silent(a, 0, maxFrames + 1) && silent(b, 0, maxFrames + 1), "large block is not silence");
    const auto out = runShared(mixer, {{0, &audio}}, 4000);
    CHECK(out.personal[7999] == .5f, "a refused call changed the mix");
    for (const int packet : {0, -5, maxFrames + 1}) {
        Config config;
        config.inputs[3].packetFrames = packet;
        bool threw = false;
        try { SoftMixer rejected(config); } catch (const std::invalid_argument&) { threw = true; }
        CHECK(threw, "accepted packetFrames %d", packet);
    }
}

void audioPathNoHeap() {
    SoftMixer mixer;
    for (int i = 0; i < 8; ++i) { mixer.setGain(i, Bus::personal, .5f); mixer.setGain(i, Bus::audience, .5f); }
    const auto in = noise(4096, 13);
    Audio personal(480 * 2), audience(480 * 2);
    long calls = 0;
    {
        RealtimeScope scope;
        for (int block = 0; block < 3000; ++block) {   // playing, starved, overfull and playing again
            const int pushes = block < 1000 ? 1 : block < 1200 ? 0 : block < 1300 ? 3 : 1;
            for (int i = 0; i < 8; ++i) for (int p = 0; p < pushes; ++p) mixer.push(i, in.data(), 480);
            mixer.setGain(block % 8, Bus::personal, float(block % 100) / 100.f);
            mixer.process(personal.data(), audience.data(), 480);
            mixer.stats(block % 8);
        }
        calls = heapCalls;
    }
    CHECK(calls == 0, "%ld heap calls", calls);
    CHECK(mixer.stats(0).starvations > 0 && mixer.stats(0).resyncs > 0, "the run missed a state");
}

void settingsDuringProcessing() {
    // Run this one under a thread sanitizer: 1 output thread, 8 capture threads, 2 control threads.
    SoftMixer mixer;
    std::atomic<bool> stop{false};
    std::atomic<int> blocks{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) threads.emplace_back([&, i] {
        const Audio packet(480 * 2, .1f);
        while (!stop.load()) { mixer.push(i, packet.data(), 480); std::this_thread::yield(); }
    });
    for (int c = 0; c < 2; ++c) threads.emplace_back([&, c] {
        for (int k = 0; !stop.load(); ++k) {
            mixer.setGain(k % 8, Bus(c), float(k % 101) / 100.f);
            mixer.setMute(k % 8, Bus((k / 8) % 2), k % 3 == 0);
            mixer.setMaster(Bus(c), float(k % 5) / 4.f);
            mixer.stats(k % 8);
            mixer.overFullScaleSamples(Bus(c));
        }
    });
    Audio personal(480 * 2), audience(480 * 2);
    float peak = 0.f;
    bool finite = true;
    for (; blocks < 3000; ++blocks) {
        mixer.process(personal.data(), audience.data(), 480);
        for (const auto* bus : {&personal, &audience}) for (const float sample : *bus) {
            finite = finite && std::isfinite(sample);
            peak = std::max(peak, std::abs(sample));
        }
        std::this_thread::yield();
    }
    stop.store(true);
    for (auto& thread : threads) thread.join();
    CHECK(finite && peak > 0.f && peak <= .8f * 1.001f, "peak %g is outside the possible range", double(peak));
    // The last setting wins.
    for (int i = 0; i < 8; ++i) for (const Bus bus : {Bus::personal, Bus::audience}) { mixer.setGain(i, bus, 1.f); mixer.setMute(i, bus, i != 3); }
    mixer.setMaster(Bus::personal, 1.f);
    const Audio packet(480 * 2, .1f);
    for (int k = 0; k < 60; ++k) { for (int i = 0; i < 8; ++i) mixer.push(i, packet.data(), 480); mixer.process(personal.data(), audience.data(), 480); }
    CHECK(std::abs(personal[959] - .1f) < 1e-6f, "the last setting did not arrive: %g", double(personal[959]));
}

void routeBuffers()
{
    using namespace ez::ownaudio;
    const auto config = routeMixerConfig();
    CHECK(SoftMixer::reserveFrames(config.inputs[0]) == 464, "route mixer reserve exceeded its budget");
    CHECK(renderTargetFrames(192) == 240 && renderTargetFrames(480) == 528,
          "render queue did not include the device period and one poll");

    constexpr int packet = 480;
    constexpr int poll = renderPollFrames;
    for (const double ppm : {-500.0, -200.0, 0.0, 200.0, 500.0}) {
        SoftMixer mixer(config);
        const Audio input(packet * 2, .5f);
        Audio personal(poll * 2), audience(poll * 2);
        mixer.setGain(0, Bus::personal, 1.f);
        int packets = 0;
        for (int frame = 0; frame < sampleRate * 30; frame += poll) {
            const double due = packets * packet * (1.0 + ppm / 1e6) +
                (packets % 37 == 19 ? 96 : 0);
            if (frame >= due) {
                for (int first = 0; first < packet; first += captureChunkFrames)
                    mixer.push(0, input.data() + first * 2, captureChunkFrames);
                ++packets;
            }
            mixer.process(personal.data(), audience.data(), poll);
        }
        const auto stats = mixer.stats(0);
        CHECK(stats.playing && !stats.starvations && !stats.droppedFrames && !stats.resyncs,
              "route buffer lost continuity with 480-frame bursts and %.0f ppm drift", ppm);
    }
}

void resetInput()
{
    Config config;
    config.inputs[0].ownClock = config.inputs[1].ownClock = false;
    SoftMixer mixer(config);
    const Audio old(960 * 2, .5f), other(960 * 2, .25f), next(480 * 2, .125f);
    Audio personal(480 * 2), audience(480 * 2);
    mixer.setGain(0, Bus::personal, 1.f);
    mixer.setGain(1, Bus::personal, 1.f);
    mixer.push(0, old.data(), 960);
    mixer.push(1, other.data(), 960);
    mixer.process(personal.data(), audience.data(), 480);
    CHECK(personal.back() == .75f, "both inputs did not become audible");

    CHECK(mixer.resetInput(0) && !mixer.stats(0).playing, "released input stayed primed");
    mixer.push(0, next.data(), 480);
    mixer.process(personal.data(), audience.data(), 480);
    CHECK(std::all_of(personal.begin(), personal.end(), [](float sample) { return sample == .25f; }),
          "released audio or gain leaked into the new input or changed its neighbour");
}

struct Test { const char* name; void (*run)(); };
constexpr Test tests[]{
    {"unity-shared-clock", unitySharedClock}, {"unity-own-clock", unityOwnClock}, {"mute-per-bus", mutePerBus},
    {"no-bus-leak", noBusLeak}, {"eight-inputs", eightInputs}, {"gain-ramp", gainRamp}, {"clip-rule", clipRule},
    {"drift-10-minutes", driftTenMinutes}, {"drift-10-minutes-odd-packet", driftTenMinutesOddPacket}, {"drift-limit", driftLimit}, {"resampler-treble", resamplerTreble}, {"starvation-and-return", starvationAndReturn},
    {"overflow-recovers", overflowRecovers}, {"block-sizes", blockSizes}, {"bad-samples", badSamples},
    {"route-buffers", routeBuffers}, {"reset-input", resetInput}, {"refuses-bad-calls", refusesBadCalls}, {"audio-path-no-heap", audioPathNoHeap}, {"settings-during-processing", settingsDuringProcessing},
};
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--list") {
        for (const auto& test : tests) std::printf("%s\n", test.name);
        return 0;
    }
    int ran = 0, failed = 0;
    for (const auto& test : tests) {
        bool wanted = argc == 1;
        for (int i = 1; i < argc; ++i) wanted = wanted || std::string(argv[i]) == test.name;
        if (!wanted) continue;
        failures = 0;
        test.run();
        std::printf("%s %s\n", failures ? "FAIL" : "PASS", test.name);
        std::fflush(stdout);
        ++ran;
        failed += failures != 0;
    }
    std::printf("%d run, %d failed\n", ran, failed);
    return ran == 0 ? 2 : failed != 0;
}
