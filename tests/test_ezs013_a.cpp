#include "ezEndpointPolicy.h"
#ifndef EZS013_BASELINE
#include "ezDeviceEnumeration.h"
#include "ezWorkerStop.h"
#endif

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cwchar>
#include <future>
#include <mutex>
#include <string>
#include <thread>

using namespace ez::endpoint;

bool test04_display_names_do_not_identify_devices()
{
    const auto fixture = [](const wchar_t* physicalLabel, const wchar_t* mixerLabel) {
        const Candidate endpoints[] = {
            {L"physical-id", physicalLabel, true, false, true
#ifndef EZS013_BASELINE
                , ez::endpoint::classifyDriver(L"HDAUDIO\\VEN_10DE", L"HDAudBus")
#endif
            },
            {L"beacn-id", mixerLabel, true, false, true
#ifndef EZS013_BASELINE
                , ez::endpoint::classifyDriver(L"TUSBAUDIO_ENUM\\VID_33AE&PID_0007&MI_01&KS\\1", L"BEACNUsbAudioks")
#endif
            }
        };
        return choose(endpoints, 2, L"physical-id", nullptr, nullptr).index == 0 &&
               choose(endpoints, 2, L"beacn-id", nullptr, nullptr).index == -1;
    };
    return fixture(L"Same label", L"Same label") &&
           fixture(L"Renamed (BEACN Mix Create)", L"Renamed speaker");
}

#ifndef EZS013_BASELINE
bool test06_renamed_feed_is_not_activated()
{
    const Candidate mixer{L"beacn-id", L"Living room", true, false, true,
        ez::endpoint::classifyDriver(L"USB\\VID_33AE&PID_0007&MI_01\\1", L"")};
    unsigned renderActivations = 0;
    const auto choice = choose(&mixer, 1, mixer.id, nullptr, nullptr);
    if (choice.index >= 0)
        ++renderActivations;
    return renderActivations == 0;
}

bool test07_worker_lives_until_latch_releases()
{
    using namespace ez::worker;
    using namespace std::chrono_literals;
    std::promise<void> release, blockedOnJoin;
    auto gate = release.get_future();
    auto reached = blockedOnJoin.get_future();
    auto worker = std::async(std::launch::async, [&] { gate.wait(); });
    bool closed = false;
    auto owner = std::async(std::launch::async, [&] {
        return stop([&](bool infinite) {
            if (!infinite)
                return worker.wait_for(5ms) == std::future_status::ready
                    ? WaitResult::finished : WaitResult::pending;
            blockedOnJoin.set_value();
            worker.wait();
            return WaitResult::finished;
        }, [&] { closed = true; }, true);
    });
    const bool blocked = reached.wait_for(1s) == std::future_status::ready &&
        owner.wait_for(0ms) == std::future_status::timeout;
    release.set_value();
    return owner.get() == WaitResult::finished && blocked && closed;
}

bool test12_checks_bound_before_indexing()
{
    int table[64]{};
    const auto enumerate = [&](unsigned count) {
        if (!ez::enumeration::fitsDeviceTable(count, table))
            return 0u;
        for (unsigned i = 0; i < count; ++i)
            table[i] = 1;
        return count;
    };
    return enumerate(64) == 64 && enumerate(65) == 0 && enumerate(500) == 0;
}

bool test13_rejects_nonstring_and_oversized_property()
{
    wchar_t name[8]{};
    const auto property = [&](bool stringType, const wchar_t* value) {
        return stringType && ez::enumeration::copyString(name, value);
    };
    return !property(false, L"fixture") && !property(true, L"eight+++")
        && property(true, L"Speaker") && std::wstring(name) == L"Speaker";
}
#endif

int main()
{
    struct Test { const char* id; bool (*run)(); };
    const Test tests[] = {
        {"04", test04_display_names_do_not_identify_devices},
#ifndef EZS013_BASELINE
        {"06", test06_renamed_feed_is_not_activated},
        {"07", test07_worker_lives_until_latch_releases},
        {"12", test12_checks_bound_before_indexing},
        {"13", test13_rejects_nonstring_and_oversized_property},
#endif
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
