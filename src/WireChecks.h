// WireChecks.h - EZS-025 W1. CLI entry points for the offline module checks.
// `ezSound.exe --mixer micchain-check` and `--mixer display-check`.
// The check logic lives in mic/MicChainChecks.h and device/DeviceDisplayChecks.h
// (shared with the stand-alone tests). Nothing here opens a device.
#pragma once
#include "EZEdition.h"
// windows.h (via JUCE) defines min/max macros; the header-only modules use std::min/std::max.
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max
#include "mic/MicChainChecks.h"
#include "mix/ChannelEqChecks.h"
#include "mix/MeterModelChecks.h"
#include "mic/SidetoneChecks.h"
#include <cstdio>
#pragma pop_macro("max")
#pragma pop_macro("min")

namespace ez { namespace wirechecks {

// Exit 0 = all pass, 1 = a check failed.
inline int micChainCheck() {
    int failed = 0;
    for (double fs : {48000.0, 44100.0}) {
        micchain::chk::Tally t;
        micchain::chk::deviceFree(fs, t);
        std::printf("%s micchain-check %.0f Hz: %d passed, %d failed\n", t.fail ? "FAIL" : "PASS", fs, t.pass, t.fail);
        failed += t.fail;
    }
    std::printf("%s micchain-check\n", failed ? "FAIL" : "PASS");
    std::fflush(stdout);
    return failed ? 1 : 0;
}


}} // namespace ez::wirechecks
