// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WindowsSessions.h"
#include "DurableFile.h"
#include "EngineProcessNames.h"
#include "Watchdog.h"

#include <shlobj.h>
#include <tlhelp32.h>
#include <cwchar>
#include <algorithm>
#include <map>

namespace ez::ownaudio {
namespace {
using namespace wasapi;
constexpr DWORD maxJournalBytes = 1024 * 1024;
std::string startupProblem;
std::size_t startupWaiting = 0;

std::wstring directory()
{
    PWSTR value = nullptr;
    check(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &value), "Local app data unavailable.");
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return value + std::wstring(L"\\EZSound");
}

bool missing(DWORD error) { return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }

std::wstring processImage(HANDLE process)
{
    std::wstring image(MAX_PATH, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process, 0, image.data(), &length)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return {};
        image.resize(32768);
        length = static_cast<DWORD>(image.size());
        if (!QueryFullProcessImageNameW(process, 0, image.data(), &length)) return {};
    }
    image.resize(length);
    return image;
}

std::wstring instanceId(IAudioSessionControl2* session)
{
    LPWSTR raw = nullptr;
    check(session->GetSessionInstanceIdentifier(&raw), "GetSessionInstanceIdentifier");
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(raw, CoTaskMemFree);
    return raw ? raw : L"";
}

std::wstring sessionIdentifier(IAudioSessionControl2* session)
{
    LPWSTR raw = nullptr;
    check(session->GetSessionIdentifier(&raw), "GetSessionIdentifier");
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(raw, CoTaskMemFree);
    return raw ? raw : L"";
}

bool matchesSessionControl(IAudioSessionControl2* control, const Session& id)
{
    DWORD pid = 0;
    return control->GetProcessId(&pid) == S_OK && pid == id.pid &&
           (id.identifier.empty() || sessionIdentifier(control) == id.identifier);
}

class SessionNotifications final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase,
    IAudioSessionNotification> {
public:
    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl* control) override {
        try {
            const std::lock_guard lock(mutex);
            sessions.emplace_back(control);
            return S_OK;
        } catch (...) {
            missed = true;
            return E_OUTOFMEMORY;
        }
    }

    std::vector<ComPtr<IAudioSessionControl>> take() {
        const std::lock_guard lock(mutex);
        if (missed) throw std::runtime_error("A render session notification was lost.");
        std::vector<ComPtr<IAudioSessionControl>> found;
        found.swap(sessions);
        return found;
    }

private:
    std::mutex mutex;
    std::atomic<bool> missed{false};
    std::vector<ComPtr<IAudioSessionControl>> sessions;
};

class EndpointSessions {
public:
    explicit EndpointSessions(IMMDevice* endpoint)
        : manager_(activate<IAudioSessionManager2>(endpoint)),
          notifications_(Microsoft::WRL::Make<SessionNotifications>()) {
        if (!notifications_) throw std::bad_alloc();
        check(manager_->RegisterSessionNotification(notifications_.Get()), "Register audio session notification");
        try {
            ComPtr<IAudioSessionEnumerator> sessions;
            check(manager_->GetSessionEnumerator(sessions.GetAddressOf()), "GetSessionEnumerator");
            int count = 0;
            check(sessions->GetCount(&count), "GetCount(sessions)");
            for (int index = 0; index < count; ++index) {
                ComPtr<IAudioSessionControl> control;
                check(sessions->GetSession(index, control.GetAddressOf()), "GetSession");
                remember(control);
            }
        } catch (...) {
            manager_->UnregisterSessionNotification(notifications_.Get());
            throw;
        }
    }

    ~EndpointSessions() { manager_->UnregisterSessionNotification(notifications_.Get()); }

    template<class Visit>
    void visit(Visit visitSession) {
        for (const auto& session : notifications_->take()) remember(session);
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            AudioSessionState state{};
            check(it->second->GetState(&state), "GetState");
            const auto found = visitSession(it->second.Get(), state);
            if (state == AudioSessionStateExpired) it = sessions_.erase(it);
            else ++it;
            if (found) break;
        }
    }

private:
    void remember(const ComPtr<IAudioSessionControl>& session) {
        ComPtr<IAudioSessionControl2> scoped;
        check(session.As(&scoped), "IAudioSessionControl2");
        auto id = instanceId(scoped.Get());
        if (id.empty()) throw std::runtime_error("Missing audio session instance identifier.");
        sessions_.insert_or_assign(std::move(id), std::move(scoped));
    }

    ComPtr<IAudioSessionManager2> manager_;
    ComPtr<SessionNotifications> notifications_;
    std::map<std::wstring, ComPtr<IAudioSessionControl2>> sessions_;
};

Level levels(ISimpleAudioVolume& volume)
{
    BOOL muted = FALSE;
    Level level;
    check(volume.GetMute(&muted), "GetMute");
    level.mute = muted != FALSE;
    check(volume.GetMasterVolume(&level.volume), "GetMasterVolume");
    return level;
}

} // namespace

std::uint64_t processCreated(HANDLE process)
{
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process, &creation, &exit, &kernel, &user)) return 0;
    return (static_cast<std::uint64_t>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
}

struct WindowsSessions::Tracker {
    std::map<std::wstring, std::unique_ptr<EndpointSessions>> endpoints;
};

WindowsSessions::WindowsSessions()
    : journal_(directory() + L"\\own-audio.journal"), tracker_(std::make_unique<Tracker>()) {}
WindowsSessions::~WindowsSessions() = default;

Inventory WindowsSessions::inventory(IMMDeviceEnumerator* devices)
{
    Inventory result;
    result.ownProcess = GetCurrentProcessId();
    result.source = deviceId(defaultRender(devices).Get());
    const auto snapshot = requireHandle(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), "Process snapshot");
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    win(Process32FirstW(snapshot.get(), &entry), "Process32FirstW");
    do {
        if (engine::isProcessorExe(entry.szExeFile, false))
            throw std::runtime_error("The FxSound route or another audio processor is active.");
        result.processes.push_back({entry.th32ProcessID, entry.th32ParentProcessID});
    } while (Process32NextW(snapshot.get(), &entry));
    win(GetLastError() == ERROR_NO_MORE_FILES, "Process32NextW");

    ComPtr<IMMDeviceCollection> endpoints;
    check(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, endpoints.GetAddressOf()),
          "EnumAudioEndpoints");
    std::vector<std::wstring> activeEndpoints;
    UINT count = 0;
    check(endpoints->GetCount(&count), "GetCount(endpoints)");
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        check(endpoints->Item(i, device.GetAddressOf()), "Get render endpoint");
        const auto id = deviceId(device.Get());
        activeEndpoints.push_back(id);
        auto& sessions = tracker_->endpoints[id];
        if (!sessions) sessions = std::make_unique<EndpointSessions>(device.Get());
        sessions->visit([&](IAudioSessionControl2* control, AudioSessionState state) {
            if (state != AudioSessionStateActive) return false;
            const auto system = control->IsSystemSoundsSession();
            check(system, "IsSystemSoundsSession");
            if (system == S_OK) return false;
            DWORD pid = 0;
            const auto processStatus = control->GetProcessId(&pid);
            check(processStatus, "GetProcessId");
            if (processStatus != S_OK || !pid)
                throw std::runtime_error("An active audio session has no single owning process.");
            if (pid == result.ownProcess) return false;
            const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
            const auto created = process ? processCreated(process.get()) : 0;
            // Keep even unreadable identities in the inventory so they can
            // disqualify a process tree. Core never silences such a session.
            result.active.push_back({pid, created, id, instanceId(control), sessionIdentifier(control),
                                     created ? processImage(process.get()) : std::wstring{}});
            return false;
        });
    }
    for (auto it = tracker_->endpoints.begin(); it != tracker_->endpoints.end();) {
        if (std::find(activeEndpoints.begin(), activeEndpoints.end(), it->first) == activeEndpoints.end())
            it = tracker_->endpoints.erase(it);
        else ++it;
    }
    return result;
}

bool WindowsSessions::acquire()
{
    if (lock_) return true;
    if (!CreateDirectoryW(directory().c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return false;
    const HANDLE file = CreateFileW((journal_ + L".lock").c_str(), GENERIC_READ | GENERIC_WRITE,
        0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    lock_.reset(file);
    return true;
}

namespace {
ReadStatus readJournalCopy(const std::wstring& path, std::vector<Entry>& entries)
{
    const auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return missing(GetLastError()) ? ReadStatus::gone : ReadStatus::unavailable;
    const Handle owned(file);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > maxJournalBytes)
        return ReadStatus::unavailable;
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    const bool valid = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) &&
                       read == bytes.size() && decodeJournal(bytes, entries);
    return valid ? ReadStatus::present : ReadStatus::unavailable;
}

bool missingJournalCopy(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && missing(GetLastError());
}
} // namespace

bool WindowsSessions::readJournal(std::vector<Entry>& entries)
{
    if (!acquire()) return false;
    const auto primary = readJournalCopy(journal_, entries);
    if (primary == ReadStatus::present) return true;
    const auto backup = readJournalCopy(journal_ + L".backup", entries);
    if (backup == ReadStatus::present) return true;
    entries.clear();
    return primary == ReadStatus::gone && backup == ReadStatus::gone;
}

bool WindowsSessions::writeJournal(const std::vector<Entry>& entries)
{
    if (!acquire()) return false;
    const auto bytes = encodeJournal(entries);
    std::vector<Entry> verified;
    if (bytes.size() > maxJournalBytes || !decodeJournal(bytes, verified)) return false;
    const auto backup = journal_ + L".backup";
    if (!wasapi::writeFileDurably(journal_, bytes) || !wasapi::writeFileDurably(backup, bytes)) return false;
    if (entries.empty()) {
        DeleteFileW(backup.c_str());
        DeleteFileW(journal_.c_str());
    }
    return true;
}

WindowsSessions::Access WindowsSessions::find(const Session& id)
{
    if (!id.created || id.instance.empty() || id.endpoint.empty()) return {ReadStatus::unavailable, {}};
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id.pid));
    if (!process) {
        const auto error = GetLastError();
        // A PID we cannot query does not establish the original process identity.
        // Recovery can still try the session identifier on the original endpoint.
        if (error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED)
            return {ReadStatus::gone, {}};
        return {ReadStatus::unavailable, {}};
    }
    const auto liveness = WaitForSingleObject(process.get(), 0);
    if (liveness == WAIT_OBJECT_0) return {ReadStatus::gone, {}};
    if (liveness != WAIT_TIMEOUT) return {ReadStatus::unavailable, {}};
    const auto created = processCreated(process.get());
    if (!created) return {ReadStatus::unavailable, {}};
    if (created != id.created) return {ReadStatus::gone, {}};

    const auto cached = std::find_if(knownSessions_.begin(), knownSessions_.end(),
        [&](const auto& item) { return item.id == id; });
    if (cached != knownSessions_.end()) {
        AudioSessionState state{};
        check(cached->control->GetState(&state), "GetState");
        if (state == AudioSessionStateExpired) return {ReadStatus::gone, {}};
        if (!matchesSessionControl(cached->control.Get(), id)) return {ReadStatus::unavailable, {}};
        return {ReadStatus::present, cached->volume, state == AudioSessionStateInactive, std::move(process)};
    }
    if (!devices_) devices_ = enumerator();
    const auto endpoint = getDevice(devices_.Get(), id.endpoint);
    auto& sessions = tracker_->endpoints[id.endpoint];
    if (!sessions) sessions = std::make_unique<EndpointSessions>(endpoint.Get());
    // A successful enumeration without this instance can seek a successor,
    // even when the original process is alive. Enumeration errors still fail.
    Access result{ReadStatus::gone, {}};
    sessions->visit([&](IAudioSessionControl2* control, AudioSessionState state) {
        if (instanceId(control) != id.instance) return false;
        if (state == AudioSessionStateExpired) {
            result.state = ReadStatus::gone;
            return true;
        }
        if (!matchesSessionControl(control, id)) {
            result.state = ReadStatus::unavailable;
            return true;
        }
        check(control->QueryInterface(IID_PPV_ARGS(result.volume.GetAddressOf())), "ISimpleAudioVolume");
        result.state = ReadStatus::present;
        result.inactive = state == AudioSessionStateInactive;
        knownSessions_.push_back({id, ComPtr<IAudioSessionControl2>(control), result.volume});
        result.process = std::move(process);
        return true;
    });
    return result;
}

Reading WindowsSessions::readLevel(const Session& id)
{
    try {
        const auto session = find(id);
        return {session.state, session.volume ? levels(*session.volume.Get()) : Level{}};
    } catch (...) {
        return {ReadStatus::unavailable, {}};
    }
}

bool WindowsSessions::sessionInactive(const Session& id)
{
    try {
        const auto session = find(id);
        return session.state == ReadStatus::present && session.inactive;
    } catch (...) {
        return false;
    }
}

ReadStatus WindowsSessions::findSuccessor(const Session& id, Session& successor)
{
    if (id.identifier.empty()) return ReadStatus::unavailable;
    try {
        if (!devices_) devices_ = enumerator();
        const auto endpoint = getDevice(devices_.Get(), id.endpoint);
        auto& sessions = tracker_->endpoints[id.endpoint];
        if (!sessions) sessions = std::make_unique<EndpointSessions>(endpoint.Get());
        ReadStatus result = ReadStatus::gone;
        sessions->visit([&](IAudioSessionControl2* control, AudioSessionState state) {
            if (state == AudioSessionStateExpired || sessionIdentifier(control) != id.identifier)
                return false;
            DWORD pid = 0;
            if (result != ReadStatus::gone || control->IsSystemSoundsSession() != S_FALSE ||
                control->GetProcessId(&pid) != S_OK || !pid) {
                result = ReadStatus::unavailable;
                return true;
            }
            const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
            const auto created = process ? processCreated(process.get()) : 0;
            Session candidate{pid, created, id.endpoint, instanceId(control), id.identifier,
                              created ? processImage(process.get()) : std::wstring{}};
            if (!process || WaitForSingleObject(process.get(), 0) != WAIT_TIMEOUT ||
                !provesSuccessorOwner(id, candidate)) {
                result = ReadStatus::unavailable;
                return true;
            }
            successor = std::move(candidate);
            result = ReadStatus::present;
            return false;
        });
        return result;
    } catch (...) {
        return ReadStatus::unavailable;
    }
}

LevelWrite WindowsSessions::setLevel(const Session& id, Level expected, Level next, LevelCheck comparison)
{
    try {
        const auto session = find(id);
        if (session.state != ReadStatus::present) return LevelWrite::failed;
        if (!matchesLevel(levels(*session.volume.Get()), expected, next, comparison)) return LevelWrite::changed;
        if (WaitForSingleObject(session.process.get(), 0) != WAIT_TIMEOUT) return LevelWrite::failed;
        auto& volume = *session.volume.Get();
        if (expected.mute != next.mute && expected.volume == next.volume)
            return SUCCEEDED(volume.SetMute(next.mute, nullptr)) ? LevelWrite::written : LevelWrite::failed;
        if (expected.mute == next.mute && expected.volume != next.volume)
            return SUCCEEDED(volume.SetMasterVolume(next.volume, nullptr)) ? LevelWrite::written : LevelWrite::failed;
    } catch (...) {}
    return LevelWrite::failed;
}

void recoverAtStartup()
{
    startupProblem.clear();
    startupWaiting = 0;
    try {
        const auto file = directory() + L"\\own-audio.journal";
        if (missingJournalCopy(file) && missingJournalCopy(file + L".backup")) return;
        Apartment apartment;
        WindowsSessions store;
        const auto recovery = recoverJournal(store);
        startupWaiting = recovery.waiting.size();
        if (!recovery.blocked) return;
    } catch (...) {}
    startupProblem = "Session journal is damaged, locked or recovery is pending.";
    OutputDebugStringW(L"EZ Sound: session journal is damaged, locked or recovery is pending.\n");
}

std::string recoveryProblem() { return startupProblem; }
std::size_t startupWaitingRestores() { return startupWaiting; }

int watchdogMain(const wchar_t* parentArg, const wchar_t* readyArg, const wchar_t* stopEventsArg)
{
    return wasapi::watchdogChild(parentArg, readyArg, stopEventsArg, [] {
        recoverAtStartup();
        return startupProblem.empty() && startupWaiting == 0;
    });
}
} // namespace ez::ownaudio
