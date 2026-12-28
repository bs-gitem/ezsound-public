// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "../../src/EqualizerDriverCodes.h"

// Install and removal rules. Every Windows call is behind Backend, so the rules run in a test without devices.
namespace ez::eqdriver {

#ifndef _WIN32
struct Device { std::wstring id; Version version{}; };
#endif

struct PinnedFile {
    const wchar_t* name;
    const char* sha256;
};

// The unchanged signed driver package of FxSound, version 14.1.0.0.
inline constexpr PinnedFile infFile{L"fxvad.inf", "ba175cfddd91b87bdda3f1df2a70249e1742e846b843381eb0438b70f91a110a"};
inline constexpr PinnedFile sysFile{L"fxvad.sys", "425629b6309000013e8cd1a9b827bee365d21c9f743873aadd0c3bc96a999d2a"};
inline constexpr PinnedFile catFile{L"fxvadntamd64.cat", "25c8dae186155d20f74feedefb4f84161e4215925b8fd0c898f68f3e50ebcd7d"};
inline constexpr PinnedFile driverFiles[]{infFile, sysFile, catFile};

inline constexpr float newDeviceVolume = 0.30f;
inline constexpr int endpointWaitMs = 15000;

enum class Copy { done, missing, failed };
enum class Install {
    done, kept, restart, cancelled, failed    // kept: Windows kept the driver that the device already has
};

// An empty folder name means the package folder, which a normal user can change.
class Backend {
public:
    virtual ~Backend() = default;
    virtual bool supportedSystem() = 0;                       // x64 Windows 10 or newer
    virtual bool fxSoundInstalled() = 0;
    virtual bool ezSoundRunning() = 0;
    virtual bool devices(std::vector<Device>& found) = 0;     // present devices with the FXVAD hardware ID
    virtual std::wstring makeProtectedFolder() = 0;           // only administrators and SYSTEM write; empty = failed
    virtual void removeFolder(const std::wstring& folder) = 0;
    virtual Copy copyFile(const wchar_t* name, const std::wstring& folder) = 0;
    virtual std::string sha256(const std::wstring& folder, const wchar_t* name) = 0;
    virtual bool signedByCatalog(const std::wstring& folder, const wchar_t* catalog, const wchar_t* member) = 0;
    virtual bool createDevice(std::wstring& id) = 0;          // on false no device is left
    virtual Install installDriver(const std::wstring& folder) = 0;
    virtual bool removeDevice(const std::wstring& id, bool& restart) = 0;
    virtual std::wstring recordedDevice() = 0;                // the device that EZ Sound made
    virtual bool recordDevice(const std::wstring& id) = 0;
    virtual void clearRecord() = 0;
    virtual std::wstring waitForEndpoint(const std::wstring& id, int milliseconds) = 0; // active render endpoint
    virtual bool setVolume(const std::wstring& endpoint, float level) = 0;
};

Code status(Backend& backend);
Code install(Backend& backend, bool dryRun);
Code remove(Backend& backend, bool dryRun);

}
