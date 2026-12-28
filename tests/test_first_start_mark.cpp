// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline: py tests/run_cpp_test.py test_first_start_mark.cpp
#include "../src/FirstStartMark.h"

#include <chrono>
#include <iostream>

int main() {
    namespace fs = std::filesystem;
    using ez::tour::FirstStartMark;
    int failures = 0;
    const auto expect = [&](bool ok, const char* detail) {
        if (!ok) {
            std::cerr << detail << '\n';
            ++failures;
        }
    };
    const auto root = fs::temp_directory_path() /
        ("ez-first-start-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);

    const FirstStartMark fresh(root / "new");
    expect(fresh.opensByItself(), "a new data folder did not open the guide");
    fs::create_directories(root / "new" / "profiles");
    expect(fresh.opensByItself(), "a guide that was never shown did not open");
    expect(fresh.markSeen(), "the seen mark was not saved");
    expect(!fresh.opensByItself(), "the guide opened again after it was shown");

    for (const char* saved : {"appearance.json", "channel-state.json", "assignments.json"}) {
        const auto folder = root / (std::string("upgrade-") + saved);
        fs::create_directories(folder);
        std::ofstream(folder / saved) << "{}";
        expect(!FirstStartMark(folder).opensByItself(), "saved data from before the guide opened it");
        expect(!fs::exists(folder / FirstStartMark::fileName), "an upgrade wrote a mark");
    }

    fs::create_directories(root / "bad");
    std::ofstream(root / "bad" / FirstStartMark::fileName) << "?";
    expect(!FirstStartMark(root / "bad").opensByItself(), "an unreadable mark opened the guide");
    expect(!FirstStartMark({}).opensByItself(), "no data folder opened the guide");

    std::error_code error;
    fs::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
