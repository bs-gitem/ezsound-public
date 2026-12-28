// SPDX-License-Identifier: AGPL-3.0-or-later
// The driver setup rules against a fake Windows. Opens no device and changes nothing on the PC.
#include "../tools/eqdriver-setup/setup.cpp"
#include "../src/EqualizerDriverFile.h"

#include <cstdio>
#include <cstring>
#include <map>

using namespace ez::eqdriver;

namespace {

int failures = 0;
#define CHECK(condition) \
    do { if (!(condition)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (false)

const Version older{13, 0, 0, 0};
const Version newer{14, 2, 0, 0};

struct Fake : Backend {
    bool system = true, fxSound = false, running = false, listFails = false, folderFails = false;
    bool copyFails = false, createFails = false, recordFails = false, removeFails = false, volumeFails = false;
    bool endpointAppears = true, trusted = true;
    bool userSwapsAfterCheck = false;   // the normal user changes the package right after it is checked
    Install installResult = Install::done;
    Version createdVersion{};
    std::vector<Device> present;
    std::wstring record;
    std::map<std::wstring, std::string> package{
        {infFile.name, infFile.sha256}, {sysFile.name, sysFile.sha256}, {catFile.name, catFile.sha256}};
    std::map<std::wstring, std::string> staged;   // file name to content, in the protected folder

    std::map<std::wstring, std::string> installedFiles;
    std::vector<std::wstring> removed;
    std::vector<float> volumes;
    int creates = 0, installs = 0, foldersRemoved = 0, waited = 0;

    bool supportedSystem() override { return system; }
    bool fxSoundInstalled() override { return fxSound; }
    bool ezSoundRunning() override { return running; }
    bool devices(std::vector<Device>& found) override {
        found = present;
        return !listFails;
    }
    std::wstring makeProtectedFolder() override { return folderFails ? L"" : L"protected"; }
    void removeFolder(const std::wstring&) override { ++foldersRemoved; staged.clear(); }
    Copy copyFile(const wchar_t* name, const std::wstring&) override {
        if (copyFails) return Copy::failed;
        if (!package.count(name)) return Copy::missing;
        staged[name] = package[name];
        return Copy::done;
    }
    std::string sha256(const std::wstring& folder, const wchar_t* name) override {
        auto& files = folder.empty() ? package : staged;
        const std::string content = files.count(name) ? files[name] : "";
        if (folder.empty() && userSwapsAfterCheck) package[name] = "swapped by the user";
        return content;
    }
    bool signedByCatalog(const std::wstring&, const wchar_t*, const wchar_t*) override { return trusted; }
    bool createDevice(std::wstring& id) override {
        if (createFails) return false;
        ++creates;
        id = LR"(ROOT\MEDIA\0007)";
        present.push_back({id, createdVersion});
        return true;
    }
    Install installDriver(const std::wstring&) override {
        ++installs;
        installedFiles = staged;
        if (installResult == Install::done || installResult == Install::restart)
            for (auto& device : present) device.version = packagedVersion;
        return installResult;
    }
    bool removeDevice(const std::wstring& id, bool& restart) override {
        restart = false;
        if (removeFails) return false;
        removed.push_back(id);
        for (std::size_t i = present.size(); i-- > 0;)
            if (present[i].id == id) present.erase(present.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    std::wstring recordedDevice() override { return record; }
    bool recordDevice(const std::wstring& id) override {
        if (recordFails) return false;
        record = id;
        return true;
    }
    void clearRecord() override { record.clear(); }
    std::wstring waitForEndpoint(const std::wstring&, int milliseconds) override {
        waited = milliseconds;
        return endpointAppears ? L"endpoint" : L"";
    }
    bool setVolume(const std::wstring&, float level) override {
        if (volumeFails) return false;
        volumes.push_back(level);
        return true;
    }
};

void nothingLeft(const Fake& f) {
    CHECK(f.present.empty());
    CHECK(f.record.empty());
    CHECK(f.volumes.empty());
}

void versions() {
    CHECK(parseVersion(L"14.1.0.0") == packagedVersion);
    CHECK(parseVersion(L"9.0.0.0") < packagedVersion);
    CHECK(parseVersion(L"14.10.0.0") > packagedVersion);
    CHECK(parseVersion(L"text") < packagedVersion);
    CHECK(parseVersion(L"") < packagedVersion);
}

void freshInstall() {
    Fake f;
    CHECK(install(f, false) == ok);
    CHECK(f.creates == 1);
    CHECK(f.installs == 1);
    CHECK(f.record == LR"(ROOT\MEDIA\0007)");
    CHECK(f.volumes == std::vector<float>{0.30f});
    CHECK(f.waited == 15000);
    CHECK(f.installedFiles.size() == 3);
    CHECK(f.foldersRemoved == 1);
    CHECK(f.removed.empty());
}

void dryRunChangesNothing() {
    Fake f;
    CHECK(install(f, true) == ok);
    CHECK(f.creates == 0);
    CHECK(f.installs == 0);
    CHECK(f.foldersRemoved == 1);
    nothingLeft(f);
}

void refusals() {
    {
        Fake f;
        f.system = false;
        CHECK(install(f, false) == refusedSystem);
        CHECK(f.installs == 0);
    }
    {
        Fake f;
        f.listFails = true;   // an unreadable list is not an empty list
        CHECK(install(f, false) == failedRead);
        CHECK(f.creates == 0);
    }
    for (const wchar_t* name : {infFile.name, sysFile.name, catFile.name}) {
        Fake changed;
        changed.package[name].back() ^= 1;
        CHECK(install(changed, false) == refusedChangedFile);
        CHECK(changed.creates == 0 && changed.installs == 0);
        Fake missing;
        missing.package.erase(name);
        CHECK(install(missing, false) == refusedMissingFile);
        CHECK(missing.creates == 0 && missing.installs == 0);
    }
    {
        Fake f;
        f.trusted = false;   // unsigned, or a signature of another publisher
        CHECK(install(f, false) == refusedSignature);
        CHECK(f.installs == 0);
        CHECK(f.foldersRemoved == 1);
        nothingLeft(f);
    }
    {
        Fake f;
        f.folderFails = true;
        CHECK(install(f, false) == failedCopy);
        CHECK(f.installs == 0);
    }
    {
        Fake f;
        f.copyFails = true;
        CHECK(install(f, false) == failedCopy);
        CHECK(f.installs == 0);
    }
}

// The files that reach Windows are the checked ones, even when the user changes the package during the run.
// startVerified with a start function of our own: nothing is started. The test runs in an empty work folder.
void onlyTheBuiltHelperStarts() {
    const std::wstring helper = L"helper.bin", other = L"renamed.bin";
    const std::string abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const auto writes = [](const std::wstring& path, const char* text) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD done = 0;
        const bool good = WriteFile(file, text, static_cast<DWORD>(std::strlen(text)), &done, nullptr) != 0;
        CloseHandle(file);
        return good;
    };
    int starts = 0;
    const auto start = [&](const std::wstring& program) {
        ++starts;
        CHECK(program == helper);
        CHECK(!writes(helper, "swapped"));
        CHECK(!MoveFileW(helper.c_str(), other.c_str()));
        CHECK(!DeleteFileW(helper.c_str()));
        return static_cast<int>(restartNeeded);
    };

    CHECK(startVerified(helper, abc, start) == refusedMissingFile);
    CHECK(starts == 0);
    CHECK(writes(helper, "abc"));
    CHECK(startVerified(helper, abc, start) == restartNeeded);   // the code of the helper comes back
    CHECK(starts == 1);
    CHECK(writes(helper, "abd"));   // released after the helper ended
    CHECK(startVerified(helper, abc, start) == refusedChangedFile);
    CHECK(starts == 1);
    DeleteFileW(helper.c_str());
    DeleteFileW(other.c_str());
}

void checkedCopyIsInstalled() {
    Fake f;
    f.userSwapsAfterCheck = true;
    const Code code = install(f, false);
    for (const auto& file : driverFiles)
        CHECK(code != ok || f.installedFiles[file.name] == file.sha256);
}

void existingDevices() {
    for (const Version version : {packagedVersion, newer}) {
        Fake f;
        f.present = {{LR"(ROOT\MEDIA\0000)", version}};
        f.fxSound = true;
        CHECK(install(f, false) == alreadyPresent);
        CHECK(f.installs == 0 && f.creates == 0);
        CHECK(f.volumes.empty());
        CHECK(f.record.empty());
    }
    {
        Fake f;   // two devices with the same hardware ID, both current
        f.present = {{LR"(ROOT\MEDIA\0000)", packagedVersion}, {LR"(ROOT\MEDIA\0001)", newer}};
        CHECK(install(f, false) == alreadyPresent);
        CHECK(status(f) == alreadyPresent);
    }
    {
        Fake f;   // one of two is older
        f.present = {{LR"(ROOT\MEDIA\0000)", packagedVersion}, {LR"(ROOT\MEDIA\0001)", older}};
        CHECK(status(f) == outdated);
        CHECK(install(f, false) == ok);
        CHECK(f.installs == 1 && f.creates == 0);
        CHECK(f.volumes.empty());   // the volume of a device that we found never changes
        CHECK(f.removed.empty());
        CHECK(f.record.empty());
    }
    {
        Fake f;
        f.present = {{LR"(ROOT\MEDIA\0000)", older}};
        f.fxSound = true;
        CHECK(install(f, false) == refusedFxSoundInstalled);
        CHECK(f.installs == 0);
    }
    for (const auto& [result, expected] : {std::pair{Install::failed, failedInstall},
                                           std::pair{Install::cancelled, cancelled},
                                           std::pair{Install::restart, restartNeeded}}) {
        Fake f;
        f.present = {{LR"(ROOT\MEDIA\0000)", older}};
        f.installResult = result;
        CHECK(install(f, false) == expected);
        CHECK(f.present.size() == 1 && f.removed.empty());
    }
    {
        Fake f;
        CHECK(status(f) == ok);
    }
}

void keptCurrentDriverOnNewDevice() {
    Fake f;
    f.installResult = Install::kept;
    f.createdVersion = packagedVersion;
    const Code code = install(f, false);
    CHECK(code == ok && f.present.size() == 1);
    CHECK(f.removed.empty());
    CHECK(f.volumes == std::vector<float>{0.30f});
}

void keptOldOrUnboundDriverOnNewDevice() {
    for (const Version version : {older, Version{}}) {
        Fake f;
        f.installResult = Install::kept;
        f.createdVersion = version;
        const Code code = install(f, false);
        CHECK(code == failedInstall && f.present.empty());
        CHECK(f.removed == std::vector<std::wstring>{LR"(ROOT\MEDIA\0007)"});
        nothingLeft(f);
    }
}

void keptOldDriverOnUpdate() {
    Fake f;
    f.installResult = Install::kept;
    f.present = {{LR"(ROOT\MEDIA\0000)", older}};
    CHECK(install(f, false) == failedInstall);
    CHECK(f.present.size() == 1 && f.removed.empty());
}

void failuresRemoveOnlyOurDevice() {
    {
        Fake f;
        f.createFails = true;
        CHECK(install(f, false) == failedCreate);
        CHECK(f.installs == 0);
        nothingLeft(f);
    }
    {
        Fake f;
        f.recordFails = true;
        CHECK(install(f, false) == failedRecord);
        CHECK(f.installs == 0);
        nothingLeft(f);
    }
    for (const auto& [result, expected] : {std::pair{Install::failed, failedInstall},
                                           std::pair{Install::cancelled, cancelled}}) {
        Fake f;
        f.installResult = result;
        CHECK(install(f, false) == expected);
        CHECK(f.removed.size() == 1);
        nothingLeft(f);
    }
    {
        Fake f;
        f.endpointAppears = false;
        CHECK(install(f, false) == failedNoEndpoint);
        CHECK(f.removed.size() == 1);
        nothingLeft(f);
    }
    {
        Fake f;
        f.volumeFails = true;
        CHECK(install(f, false) == failedVolume);
        nothingLeft(f);
    }
    {
        Fake f;   // the cleanup fails too: the record stays so that "remove" can finish
        f.installResult = Install::failed;
        f.removeFails = true;
        CHECK(install(f, false) == failedCleanup);
        CHECK(f.record == LR"(ROOT\MEDIA\0007)");
    }
}

void restartNeededKeepsTheDevice() {
    for (const bool appears : {true, false}) {
        Fake f;
        f.installResult = Install::restart;
        f.endpointAppears = appears;
        CHECK(install(f, false) == restartNeeded);
        CHECK(f.present.size() == 1 && f.removed.empty());
        CHECK(f.record == LR"(ROOT\MEDIA\0007)");
        CHECK(f.volumes.size() == (appears ? 1u : 0u));
    }
}

Fake installedByUs() {
    Fake f;
    f.present = {{LR"(ROOT\MEDIA\0000)", packagedVersion}, {LR"(ROOT\MEDIA\0007)", packagedVersion}};
    f.record = LR"(root\media\0007)";   // instance IDs ignore case
    return f;
}

void removal() {
    {
        Fake f = installedByUs();
        CHECK(remove(f, false) == ok);
        CHECK(f.removed == std::vector<std::wstring>{LR"(ROOT\MEDIA\0007)"});
        CHECK(f.present.size() == 1);
        CHECK(f.record.empty());
    }
    {
        Fake f = installedByUs();
        CHECK(remove(f, true) == ok);
        CHECK(f.removed.empty() && !f.record.empty());
    }
    {
        Fake f = installedByUs();
        f.record.clear();
        CHECK(remove(f, false) == refusedNothingOfOurs);
        CHECK(f.removed.empty());
    }
    {
        Fake f = installedByUs();
        f.fxSound = true;
        CHECK(remove(f, false) == refusedFxSoundInstalled);
        CHECK(f.removed.empty() && !f.record.empty());
    }
    {
        Fake f = installedByUs();
        f.running = true;
        CHECK(remove(f, false) == refusedEzSoundRunning);
        CHECK(f.removed.empty());
    }
    {
        Fake f = installedByUs();
        f.removeFails = true;
        CHECK(remove(f, false) == failedRemove);
        CHECK(!f.record.empty());
    }
    {
        Fake f = installedByUs();
        f.record = LR"(ROOT\MEDIA\0009)";   // the recorded device is gone
        CHECK(remove(f, false) == refusedNothingOfOurs);
        CHECK(f.removed.empty() && f.record.empty());
    }
}

}

int main() {
    versions();
    freshInstall();
    dryRunChangesNothing();
    refusals();
    onlyTheBuiltHelperStarts();
    checkedCopyIsInstalled();
    existingDevices();
    keptCurrentDriverOnNewDevice();
    keptOldOrUnboundDriverOnNewDevice();
    keptOldDriverOnUpdate();
    failuresRemoveOnlyOurDevice();
    restartNeededKeepsTheDevice();
    removal();
    std::printf("%s eqdriver-setup: %d failed checks\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
