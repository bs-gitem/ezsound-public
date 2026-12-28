#include "ezAudioOperations.h"

#include <array>
#include <cstdio>

bool test10_com_cleanup()
{
    for (const long result : {-1L, 0L, 1L})
    {
        unsigned work = 0;
        unsigned cleanup = 0;
        const auto status = ez::audio::runWithCom([&] { return result; },
            [&] { ++cleanup; }, [&] { ++work; return 17UL; });
        const bool ready = result >= 0;
        if (work != static_cast<unsigned>(ready) || cleanup != static_cast<unsigned>(ready) ||
            status != (ready ? 17UL : static_cast<unsigned long>(result)))
            return false;
    }
    return true;
}

struct Client
{
    long startResult = 0;
    long stopResult = 0;
    unsigned starts = 0;
    unsigned stops = 0;
    long Start() { ++starts; return startResult; }
    long Stop() { ++stops; return stopResult; }
};

bool test15_partial_start_and_stop_failures()
{
    Client capture{-1}, render;
    if (ez::audio::changeStreams(capture, render, true) != -1 || render.starts != 0)
        return false;
    capture.startResult = 0;
    render.startResult = -2;
    if (ez::audio::changeStreams(capture, render, true) != -2 || capture.stops != 1)
        return false;
    capture.stopResult = -3;
    if (ez::audio::changeStreams(capture, render, false) != -3 || render.stops != 1)
        return false;
    capture.stopResult = 0;
    render.stopResult = -4;
    return ez::audio::changeStreams(capture, render, false) == -4 && capture.stops == 3;
}

bool test16_different_format_refused()
{
    struct Format { int nChannels, nSamplesPerSec, wBitsPerSample, nBlockAlign, wFormatTag; };
    const Format requested{2, 48000, 32, 8, 3};
    const Format closest{6, 44100, 32, 24, 3};
    return ez::audio::sameFrameLayout(requested, requested)
        && !ez::audio::sameFrameLayout(requested, closest);
}

// test17 (defer a packet until the render buffer has room) moved to test_ezsb2_ops.cpp:
// the FIFO in ez::audio::pumpCapture() replaced packetFits/consumePacket and also covers a packet larger than the buffer.

int main()
{
    struct Test { const char* id; bool (*run)(); };
    const Test tests[] = {
        {"10", test10_com_cleanup},
        {"15", test15_partial_start_and_stop_failures},
        {"16", test16_different_format_refused},
    };
    bool pass = true;
    for (const auto& test : tests)
    {
        const bool result = test.run();
        std::printf("%s %s\n", test.id, result ? "PASS" : "FAIL");
        pass = pass && result;
    }
    return pass ? 0 : 1;
}
