#include "ezRegistryOperations.h"
#include "ezStateJournal.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

constexpr int PT_MAX_GENERIC_STRLEN = 512, REG_CURRENT_USER = 4;
constexpr wchar_t expectedPath[] = L"SOFTWARE\\EZSound\\13\\23\\devices\\playback_recovery_v1";
std::vector<BYTE> stored;
unsigned openKeys = 0;

LSTATUS fakeCreate(HKEY root, const wchar_t* path, DWORD, void*, DWORD, REGSAM,
                   void*, HKEY* key, DWORD*)
{
    if (root != HKEY_CURRENT_USER || std::wstring(path) != expectedPath)
        return ERROR_ACCESS_DENIED;
    *key = reinterpret_cast<HKEY>(1);
    ++openKeys;
    return ERROR_SUCCESS;
}

LSTATUS fakeSet(HKEY key, const wchar_t*, DWORD, DWORD type, const BYTE* data, DWORD size)
{
    if (key != reinterpret_cast<HKEY>(1) || openKeys != 1 || type != REG_BINARY)
        return ERROR_INVALID_HANDLE;
    stored.assign(data, data + size);
    return ERROR_SUCCESS;
}

LSTATUS fakeClose(HKEY key)
{
    if (key != reinterpret_cast<HKEY>(1) || openKeys != 1)
        return ERROR_INVALID_HANDLE;
    --openKeys;
    return ERROR_SUCCESS;
}

LSTATUS fakeGet(HKEY root, const wchar_t* path, const wchar_t*, DWORD type, DWORD*, void* data, DWORD* size)
{
    if (root != HKEY_CURRENT_USER || std::wstring(path) != expectedPath || type != RRF_RT_REG_BINARY)
        return ERROR_ACCESS_DENIED;
    if (stored.empty())
        return ERROR_FILE_NOT_FOUND;
    if (*size < stored.size())
        return ERROR_MORE_DATA;
    std::memcpy(data, stored.data(), stored.size());
    *size = static_cast<DWORD>(stored.size());
    return ERROR_SUCCESS;
}

LSTATUS fakeDelete(HKEY root, const wchar_t* path)
{
    if (root != HKEY_CURRENT_USER || std::wstring(path) != expectedPath)
        return ERROR_ACCESS_DENIED;
    stored.clear();
    return ERROR_SUCCESS;
}

#define RegCreateKeyExW fakeCreate
#define RegSetValueExW fakeSet
#define RegCloseKey fakeClose
#define RegGetValueW fakeGet
#define RegDeleteKeyW fakeDelete
// INSERT_JOURNAL
#undef RegCreateKeyExW
#undef RegSetValueExW
#undef RegCloseKey
#undef RegGetValueW
#undef RegDeleteKeyW

bool test21_registry_snapshot_round_trips_after_failed_switch()
{
    {
        PlaybackSnapshot before{};
        wcscpy_s(before.endpoint, L"fixture-endpoint");
        before.volume = 0.17f;
        before.muted = 1;
        if (savePlaybackSnapshot(before) != ERROR_SUCCESS || openKeys != 0 || stored.empty())
            return false;
    }

    // The process that saved the original settings is gone. The new process has only the journal.
    float currentVolume = 0.80f;
    int currentMute = 0;
    {
        PlaybackSnapshot attempt{};
        if (readPlaybackSnapshot(attempt) != ERROR_SUCCESS ||
            ez::state::restorePending([] { return E_ACCESSDENIED; },
                [] { return HRESULT_FROM_WIN32(clearPlaybackSnapshot()); }) != E_ACCESSDENIED || stored.empty())
            return false;
    }
    {
        PlaybackSnapshot recovered{};
        if (readPlaybackSnapshot(recovered) != ERROR_SUCCESS ||
            wcscmp(recovered.endpoint, L"fixture-endpoint") != 0)
            return false;
        const auto restored = ez::state::restorePending([&] {
            currentVolume = recovered.volume;
            currentMute = recovered.muted;
            return S_OK;
        }, [] { return HRESULT_FROM_WIN32(clearPlaybackSnapshot()); });
        return SUCCEEDED(restored) && stored.empty() && currentVolume == 0.17f && currentMute == 1;
    }
}

int main()
{
    const bool restored = test21_registry_snapshot_round_trips_after_failed_switch();
    std::printf("21 %s\n", restored ? "PASS" : "FAIL");
    return restored ? 0 : 1;
}
