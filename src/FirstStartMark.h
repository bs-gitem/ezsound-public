// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

// Decides whether the first-start guide opens by itself. No window and no JUCE, so a plain compiler can test it.
// The mark file holds "owed" (a first start, guide not yet shown) or "seen" (shown). With no mark, a data folder that already holds
// EZ Sound settings is an upgrade and the guide stays closed.
namespace ez::tour {

// The Settings button and the last step of the guide use this one name.
inline constexpr const char* showGuideText = "Show the guide";

class FirstStartMark {
public:
    static constexpr const char* fileName = "first-start-guide.txt";

    // An empty folder name means "nothing is persisted": the guide never opens by itself.
    explicit FirstStartMark(std::filesystem::path dataFolder) : folder(std::move(dataFolder)) {}

    // Call before EZ Sound writes anything. Records "owed" at a true first start.
    bool opensByItself() const {
        if (folder.empty()) return false;
        std::error_code error;
        const auto mark = folder / fileName;
        if (std::filesystem::exists(mark, error)) {
            std::string state;
            std::ifstream(mark) >> state;
            return state == "owed";
        }
        if (error || hasSavedData()) return false;
        write("owed");
        return true;
    }

    // The guide is on screen. It does not open by itself again.
    bool markSeen() const { return write("seen"); }

private:
    bool hasSavedData() const {
        for (const char* name : {"profiles", "appearance.json", "assignments.json", "assignments-backup.json",
                                 "channel-state.json", "channels.json", "console-settings.json"}) {
            std::error_code error;
            if (std::filesystem::exists(folder / name, error)) return true;
        }
        return false;
    }

    bool write(const char* state) const {
        if (folder.empty()) return false;
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::ofstream out(folder / fileName, std::ios::trunc);
        out << state << '\n';
        return static_cast<bool>(out.flush());
    }

    std::filesystem::path folder;
};

} // namespace ez::tour
