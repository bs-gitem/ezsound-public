#include "EZPublicDspSnapshot.h"

#include <cassert>
#include <limits>
#include <thread>

using ez::dsp::Settings;
using ez::dsp::SnapshotExchange;

struct Update
{
    unsigned sequence = 0;
    Settings settings;
};

Update makeUpdate(unsigned sequence)
{
    Update result;
    result.sequence = sequence;
    auto& settings = result.settings;
    settings.bandCount = sequence % Settings::maxBands + 1;
    settings.eqOn = sequence % 2 != 0;
    settings.filterQ = 1 + sequence % 8;
    settings.masterGain = float(sequence % 31) - 15;
    settings.effectSettings.values.fill(sequence % 4);
    for (int band = 0; band < settings.bandCount; ++band)
        settings.bands[band] = {float(20 + 100 * band + sequence % 30), float(sequence % 15)};
    return result;
}

int main()
{
    SnapshotExchange<Update> exchange;
    auto received = makeUpdate(99);
    assert(!exchange.take(received));
    assert(received.sequence == 99);
    exchange.publish(makeUpdate(1));
    exchange.publish(makeUpdate(2));
    assert(exchange.take(received) && received.sequence == 2);
    assert(!exchange.take(received));

    auto invalid = received.settings;
    invalid.bandCount = Settings::maxBands + 1;
    assert(!invalid.valid());
    invalid = received.settings;
    invalid.bands[0].gain = std::numeric_limits<float>::quiet_NaN();
    assert(!invalid.valid());
    invalid = received.settings;
    invalid.filterQ = 0;
    assert(!invalid.valid());

    constexpr unsigned last = 100000;
    std::thread producer([&] {
        for (unsigned sequence = 3; sequence <= last; ++sequence)
            exchange.publish(makeUpdate(sequence));
    });
    unsigned previous = 2;
    while (previous != last)
    {
        if (!exchange.take(received))
        {
            std::this_thread::yield();
            continue;
        }
        assert(received.sequence > previous && received.sequence <= last);
        previous = received.sequence;
        const auto expected = makeUpdate(previous).settings;
        const auto& actual = received.settings;
        assert(actual.valid());
        assert(actual.bandCount == expected.bandCount);
        assert(actual.eqOn == expected.eqOn);
        assert(actual.filterQ == expected.filterQ);
        assert(actual.masterGain == expected.masterGain);
        assert(actual.effectSettings.values == expected.effectSettings.values);
        for (int band = 0; band < actual.bandCount; ++band)
        {
            assert(actual.bands[band].frequency == expected.bands[band].frequency);
            assert(actual.bands[band].gain == expected.bands[band].gain);
        }
    }
    producer.join();
    assert(!exchange.take(received));
}
