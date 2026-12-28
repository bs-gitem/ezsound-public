// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <string>

// What the app and ezSound-eq-driver.exe both know: the device, the driver version and the exit codes.
namespace ez::eqdriver {

inline constexpr wchar_t hardwareId[] = L"Root\\FXVAD";
using Version = std::array<std::uint32_t, 4>;
inline constexpr Version packagedVersion{14, 1, 0, 0};

inline Version parseVersion(const std::wstring& text) {
    Version version{};
    std::size_t part = 0;
    for (const wchar_t c : text) {
        if (c == L'.') {
            if (++part == version.size()) break;
        } else if (c >= L'0' && c <= L'9') {
            version[part] = version[part] * 10 + static_cast<std::uint32_t>(c - L'0');
        } else {
            return {};   // unreadable counts as older than every real version
        }
    }
    return version;
}

enum Code : int {
    ok = 0,
    alreadyPresent = 10,
    restartNeeded = 11,
    outdated = 12,              // status only
    refusedSystem = 20,
    refusedFxSoundInstalled = 21,
    refusedMissingFile = 22,
    refusedChangedFile = 23,
    refusedSignature = 24,
    refusedEzSoundRunning = 25,
    refusedNothingOfOurs = 26,
    refusedBusy = 27,
    refusedArguments = 28,
    refusedNotInstalled = 29,
    cancelled = 30,
    failedCopy = 40,
    failedRead = 41,
    failedCreate = 42,
    failedRecord = 43,
    failedInstall = 44,
    failedNoEndpoint = 45,
    failedVolume = 46,
    failedRemove = 47,
    failedCleanup = 48,
};

inline bool succeeded(int code) { return code == ok || code == alreadyPresent; }

// One plain sentence for each exit code. The app and the program show the same words.
inline const char* sentence(int code) {
    switch (code) {
        case ok: return "Done.";
        case alreadyPresent: return "The FxSound driver is already installed. Nothing changed.";
        case restartNeeded: return "Restart Windows to finish the driver setup.";
        case outdated: return "An older FxSound driver is installed.";
        case refusedSystem: return "The FxSound driver needs 64-bit Intel or AMD Windows 10 or newer. Nothing changed.";
        case refusedFxSoundInstalled: return "FxSound is installed, so EZ Sound leaves its driver alone. Nothing changed.";
        case refusedMissingFile: return "A driver file is missing. Install EZ Sound again. Nothing was installed.";
        case refusedChangedFile: return "A driver file was changed. Install EZ Sound again. Nothing was installed.";
        case refusedSignature: return "Windows does not accept the driver signature. Nothing was installed.";
        case refusedEzSoundRunning: return "Close EZ Sound first. Nothing was removed.";
        case refusedNothingOfOurs: return "EZ Sound did not install a driver device on this PC. Nothing was removed.";
        case refusedBusy: return "Another driver setup is running. Wait for it to finish.";
        case refusedArguments: return "Use: ezSound-eq-driver status, install [--dry-run] or remove [--dry-run].";
        case refusedNotInstalled: return "Install EZ Sound with its installer first. Nothing changed.";
        case cancelled: return "You cancelled the driver setup. Nothing was installed.";
        case failedCopy: return "Windows could not copy the driver files to a protected folder. Nothing was installed.";
        case failedRead: return "Windows could not list the sound devices. Nothing changed.";
        case failedCreate: return "Windows could not create the sound device. Nothing was installed.";
        case failedRecord: return "Windows could not save the driver record. The new device was removed.";
        case failedInstall: return "Windows could not install the driver. No new device was kept.";
        case failedNoEndpoint: return "Windows made no playback device for the driver. The new device was removed.";
        case failedVolume: return "Windows could not lower the volume of the new device. The new device was removed.";
        case failedRemove: return "Windows could not remove the device.";
        case failedCleanup: return "Driver setup failed and the new device is still there. Run ezSound-eq-driver remove.";
        default: return "Driver setup failed.";
    }
}

}
