// SPDX-License-Identifier: AGPL-3.0-or-later
#ifdef _WIN32
#include "../../src/EqualizerDriverProbe.h"
#endif
#include "setup.h"

#include <cwctype>

namespace ez::eqdriver {
namespace {

bool sameId(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::towupper(a[i]) != std::towupper(b[i])) return false;
    return true;
}

bool anyOlder(const std::vector<Device>& found) {
    for (const Device& device : found)
        if (device.version < packagedVersion) return true;
    return false;
}

Code copyFiles(Backend& backend, const std::wstring& folder) {
    for (const PinnedFile& file : driverFiles) {
        const Copy result = backend.copyFile(file.name, folder);
        if (result == Copy::missing) return refusedMissingFile;
        if (result != Copy::done) return failedCopy;
    }
    return ok;
}

Code checkFiles(Backend& backend, const std::wstring& folder) {
    for (const PinnedFile& file : driverFiles)
        if (backend.sha256(folder, file.name) != file.sha256) return refusedChangedFile;
    for (const PinnedFile* member : {&infFile, &sysFile})
        if (!backend.signedByCatalog(folder, catFile.name, member->name)) return refusedSignature;
    return ok;
}

// A private copy of the driver files that a normal user cannot change. Removed when it goes out of scope.
class Staged {
public:
    explicit Staged(Backend& b) : backend(b), folder(b.makeProtectedFolder()) {}
    ~Staged() { if (!folder.empty()) backend.removeFolder(folder); }
    Staged(const Staged&) = delete;
    Staged& operator=(const Staged&) = delete;

    // The check runs on the copy, never on the files in the package folder.
    Code prepare() {
        if (folder.empty()) return failedCopy;
        if (const Code code = copyFiles(backend, folder); code != ok) return code;
        if (const Code code = checkFiles(backend, folder); code != ok) return code;
        return ok;
    }

    Backend& backend;
    const std::wstring folder;
};

// Removes the device that this run made. Returns the reason, or failedCleanup when the device stays.
Code discard(Backend& backend, const std::wstring& id, Code reason) {
    bool restart = false;
    if (!backend.removeDevice(id, restart)) return failedCleanup;
    backend.clearRecord();
    return reason;
}

// Updates devices that exist. Nothing is removed and no volume changes.
Code update(Backend& backend, const std::wstring& folder) {
    switch (backend.installDriver(folder)) {
        case Install::restart: return restartNeeded;
        case Install::cancelled: return cancelled;
        case Install::failed: return failedInstall;
        case Install::kept:
        case Install::done: break;
    }
    std::vector<Device> found;
    if (!backend.devices(found)) return failedRead;
    return found.empty() || anyOlder(found) ? failedInstall : ok;
}

Code create(Backend& backend, const std::wstring& folder) {
    std::wstring id;
    if (!backend.createDevice(id)) return failedCreate;
    // Recorded before the install, so that "remove" can find the device after a crash.
    if (!backend.recordDevice(id)) return discard(backend, id, failedRecord);

    const Install result = backend.installDriver(folder);
    if (result == Install::cancelled) return discard(backend, id, cancelled);
    if (result == Install::failed) return discard(backend, id, failedInstall);
    if (result == Install::kept) {
        std::vector<Device> found;
        if (!backend.devices(found)) return discard(backend, id, failedRead);
        bool currentDriver = false;
        for (const Device& device : found) {
            if (sameId(device.id, id) && device.version >= packagedVersion) {
                currentDriver = true;
                break;
            }
        }
        if (!currentDriver) return discard(backend, id, failedInstall);
    }

    const std::wstring endpoint = backend.waitForEndpoint(id, endpointWaitMs);
    if (endpoint.empty()) {
        if (result == Install::restart) return restartNeeded;
        return discard(backend, id, failedNoEndpoint);
    }
    // A new device starts at full volume. Lower it so that the first start is not loud.
    if (!backend.setVolume(endpoint, newDeviceVolume)) return discard(backend, id, failedVolume);
    return result == Install::restart ? restartNeeded : ok;
}

}

Code status(Backend& backend) {
    std::vector<Device> found;
    if (!backend.devices(found)) return failedRead;
    if (found.empty()) return ok;
    return anyOlder(found) ? outdated : alreadyPresent;
}

Code install(Backend& backend, bool dryRun) {
    if (!backend.supportedSystem()) return refusedSystem;
    std::vector<Device> found;
    if (!backend.devices(found)) return failedRead;
    if (!found.empty() && !anyOlder(found)) return alreadyPresent;
    if (!found.empty() && backend.fxSoundInstalled()) return refusedFxSoundInstalled;

    Staged staged(backend);
    if (const Code code = staged.prepare(); code != ok) return code;
    if (dryRun) return ok;
    return found.empty() ? create(backend, staged.folder) : update(backend, staged.folder);
}

Code remove(Backend& backend, bool dryRun) {
    const std::wstring recorded = backend.recordedDevice();
    if (recorded.empty()) return refusedNothingOfOurs;
    if (backend.fxSoundInstalled()) return refusedFxSoundInstalled;   // FxSound uses the same hardware ID
    if (backend.ezSoundRunning()) return refusedEzSoundRunning;
    std::vector<Device> found;
    if (!backend.devices(found)) return failedRead;
    for (const Device& device : found) {
        if (!sameId(device.id, recorded)) continue;   // only the device that EZ Sound made
        if (dryRun) return ok;
        bool restart = false;
        if (!backend.removeDevice(device.id, restart)) return failedRemove;
        backend.clearRecord();
        return restart ? restartNeeded : ok;
    }
    // The recorded device is gone, or its ID now belongs to other hardware.
    if (!dryRun) backend.clearRecord();
    return refusedNothingOfOurs;
}

}
