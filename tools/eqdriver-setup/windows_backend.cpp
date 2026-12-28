// SPDX-License-Identifier: AGPL-3.0-or-later
// The real Windows calls behind eqdriver::Backend. No test runs this file.
#include "windows_backend.h"
#include "../../src/EqualizerDriverFile.h"

#include <cfgmgr32.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <mscat.h>
#include <bcrypt.h>
#include <msi.h>
#include <newdev.h>
#include <sddl.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "msi.lib")
#pragma comment(lib, "newdev.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "wintrust.lib")

namespace ez::eqdriver {
namespace {

constexpr wchar_t recordKey[] = LR"(Software\EZSound\EqualizerDriver)";
constexpr wchar_t recordValue[] = L"InstanceId";
// One upgrade code for every FxSound installer (app/Installer/fxsound.aip).
constexpr wchar_t fxSoundUpgradeCode[] = L"{1CA2081B-0D5A-41DF-86E8-2788204CE340}";
constexpr wchar_t signer[] = L"Microsoft Windows Hardware Compatibility Publisher";

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
    CoTaskMemFree(path);
    return result;
}

std::wstring hex(const BYTE* bytes, DWORD count, const wchar_t* digits) {
    std::wstring text;
    for (DWORD i = 0; i < count; ++i) {
        text += digits[bytes[i] >> 4];
        text += digits[bytes[i] & 15];
    }
    return text;
}

// 1 = signed by the expected publisher, 0 = not, with one hash algorithm of the catalog.
bool verifyMember(const std::wstring& catalog, const std::wstring& member, const wchar_t* algorithm) {
    File file(member);
    if (!file) return false;
    HCATADMIN admin = nullptr;
    const GUID driverAction = DRIVER_ACTION_VERIFY;
    if (!CryptCATAdminAcquireContext2(&admin, &driverAction, algorithm, nullptr, 0)) return false;
    BYTE hash[64]{};
    DWORD size = sizeof(hash);
    bool good = false;
    if (CryptCATAdminCalcHashFromFileHandle2(admin, file.handle, &size, hash, 0)) {
        const std::wstring tag = hex(hash, size, L"0123456789ABCDEF");
        WINTRUST_CATALOG_INFO info{};
        info.cbStruct = sizeof(info);
        info.pcwszCatalogFilePath = catalog.c_str();
        info.pcwszMemberTag = tag.c_str();
        info.pcwszMemberFilePath = member.c_str();
        info.hMemberFile = file.handle;
        info.pbCalculatedFileHash = hash;
        info.cbCalculatedFileHash = size;
        info.hCatAdmin = admin;
        WINTRUST_DATA data{};
        data.cbStruct = sizeof(data);
        data.dwUIChoice = WTD_UI_NONE;
        data.fdwRevocationChecks = WTD_REVOKE_NONE;
        data.dwUnionChoice = WTD_CHOICE_CATALOG;
        data.pCatalog = &info;
        data.dwStateAction = WTD_STATEACTION_VERIFY;
        data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
        GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        if (WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data) == ERROR_SUCCESS) {
            CRYPT_PROVIDER_DATA* provider = WTHelperProvDataFromStateData(data.hWVTStateData);
            CRYPT_PROVIDER_SGNR* sgnr = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
            if (sgnr && sgnr->csCertChain > 0) {
                wchar_t name[256]{};
                CertGetNameStringW(sgnr->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256);
                good = wcscmp(name, signer) == 0;
            }
        }
        data.dwStateAction = WTD_STATEACTION_CLOSE;
        WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    }
    CryptCATAdminReleaseContext(admin, 0);
    return good;
}

// True when the endpoint's device, or a parent of it, is the given device instance.
bool endpointBelongsTo(const wchar_t* endpoint, const std::wstring& instance) {
    std::wstring path = LR"(SWD\MMDEVAPI\)";
    path += endpoint;
    DEVINST node = 0;
    if (CM_Locate_DevNodeW(&node, path.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return false;
    for (int depth = 0; depth < 8; ++depth) {
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        if (CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return false;
        if (_wcsicmp(id, instance.c_str()) == 0) return true;
        DEVINST parent = 0;
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) return false;
        node = parent;
    }
    return false;
}

template <typename T> struct Com {
    T* pointer = nullptr;
    ~Com() { if (pointer) pointer->Release(); }
    T* operator->() const { return pointer; }
    void** put() { return reinterpret_cast<void**>(&pointer); }
};

bool enumerator(Com<IMMDeviceEnumerator>& result) {
    const HRESULT started = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(started) && started != RPC_E_CHANGED_MODE) return false;
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), result.put()));
}

class WindowsBackend final : public Backend {
public:
    explicit WindowsBackend(std::wstring folder) : package(std::move(folder)) {}

    bool supportedSystem() override {
        using RtlVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
        using Wow2 = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
        const auto ntdll = GetModuleHandleW(L"ntdll.dll");
        const auto kernel = GetModuleHandleW(L"kernel32.dll");
        const auto version = ntdll ? reinterpret_cast<RtlVersion>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
        const auto machine = kernel ? reinterpret_cast<Wow2>(GetProcAddress(kernel, "IsWow64Process2")) : nullptr;
        OSVERSIONINFOW info{sizeof(info)};
        USHORT process = 0, native = 0;
        return version && machine && version(&info) == 0 && info.dwMajorVersion >= 10
               && machine(GetCurrentProcess(), &process, &native) && native == IMAGE_FILE_MACHINE_AMD64;
    }

    bool fxSoundInstalled() override {
        wchar_t product[39]{};
        if (MsiEnumRelatedProductsW(fxSoundUpgradeCode, 0, 0, product) == ERROR_SUCCESS) return true;
        for (const auto& folder : {knownFolder(FOLDERID_ProgramFiles), knownFolder(FOLDERID_ProgramFilesX86)})
            if (!folder.empty()
                && GetFileAttributesW((folder + LR"(\FxSound LLC\FxSound\FxSound.exe)").c_str()) != INVALID_FILE_ATTRIBUTES)
                return true;
        return false;
    }

    // A failed look counts as running, so that nothing is removed under the app.
    bool ezSoundRunning() override {
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return true;
        PROCESSENTRY32W process{sizeof(process)};
        bool running = false;
        if (!Process32FirstW(snapshot, &process)) running = true;
        else do {
            running = running || _wcsicmp(process.szExeFile, L"ezSound.exe") == 0;
        } while (Process32NextW(snapshot, &process));
        CloseHandle(snapshot);
        return running;
    }

    bool devices(std::vector<Device>& found) override { return listDevices(found); }

    // Program Files: a normal user cannot create, rename or delete anything there.
    std::wstring makeProtectedFolder() override {
        const std::wstring parent = knownFolder(FOLDERID_ProgramFiles);
        GUID guid{};
        wchar_t name[40]{};
        if (parent.empty() || FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, 40)) return {};
        SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, FALSE};
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAG:BAD:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)",
                SDDL_REVISION_1, &attributes.lpSecurityDescriptor, nullptr))
            return {};
        const std::wstring folder = parent + L"\\EZSound-driver-" + name;
        const bool made = CreateDirectoryW(folder.c_str(), &attributes) != 0;
        LocalFree(attributes.lpSecurityDescriptor);
        return made ? folder : std::wstring{};
    }

    void removeFolder(const std::wstring& folder) override {
        for (const PinnedFile& file : driverFiles) DeleteFileW(path(folder, file.name).c_str());
        RemoveDirectoryW(folder.c_str());
    }

    Copy copyFile(const wchar_t* name, const std::wstring& folder) override {
        const std::wstring target = path(folder, name);
        if (CopyFileW(path({}, name).c_str(), target.c_str(), TRUE)) {
            SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL);
            return Copy::done;
        }
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Copy::missing : Copy::failed;
    }

    std::string sha256(const std::wstring& folder, const wchar_t* name) override {
        File file(path(folder, name));
        return file ? eqdriver::sha256(file.handle) : std::string();
    }

    bool signedByCatalog(const std::wstring& folder, const wchar_t* catalog, const wchar_t* member) override {
        const std::wstring list = path(folder, catalog), file = path(folder, member);
        return verifyMember(list, file, BCRYPT_SHA256_ALGORITHM) || verifyMember(list, file, BCRYPT_SHA1_ALGORITHM);
    }

    bool createDevice(std::wstring& id) override {
        DeviceList list{SetupDiCreateDeviceInfoList(&mediaClass, nullptr)};
        if (list.handle == INVALID_HANDLE_VALUE) return false;
        SP_DEVINFO_DATA info{sizeof(info)};
        if (!SetupDiCreateDeviceInfoW(list.handle, L"MEDIA", &mediaClass, nullptr, nullptr, DICD_GENERATE_ID, &info))
            return false;
        wchar_t ids[sizeof(hardwareId) / sizeof(wchar_t) + 1]{};   // REG_MULTI_SZ: two zero characters at the end
        wcscpy_s(ids, hardwareId);
        if (!SetupDiSetDeviceRegistryPropertyW(list.handle, &info, SPDRP_HARDWAREID,
                reinterpret_cast<const BYTE*>(ids), sizeof(ids))
            || !SetupDiCallClassInstaller(DIF_REGISTERDEVICE, list.handle, &info))
            return false;
        wchar_t instance[MAX_DEVICE_ID_LEN]{};
        if (!SetupDiGetDeviceInstanceIdW(list.handle, &info, instance, MAX_DEVICE_ID_LEN, nullptr)) {
            SetupDiCallClassInstaller(DIF_REMOVE, list.handle, &info);
            return false;
        }
        id = instance;
        return true;
    }

    // No force flag: Windows keeps a driver that is the same or better.
    Install installDriver(const std::wstring& folder) override {
        BOOL restart = FALSE;
        if (UpdateDriverForPlugAndPlayDevicesW(nullptr, hardwareId, path(folder, infFile.name).c_str(), 0, &restart))
            return restart ? Install::restart : Install::done;
        const DWORD error = GetLastError();
        if (error == ERROR_NO_MORE_ITEMS) return Install::kept;
        // 0xE000024B: the user answered "Don't install" to the publisher question.
        return error == ERROR_CANCELLED || error == 0xE000024B ? Install::cancelled : Install::failed;
    }

    bool removeDevice(const std::wstring& id, bool& restart) override {
        DeviceList list{SetupDiCreateDeviceInfoList(nullptr, nullptr)};
        SP_DEVINFO_DATA info{sizeof(info)};
        BOOL reboot = FALSE;
        if (list.handle == INVALID_HANDLE_VALUE
            || !SetupDiOpenDeviceInfoW(list.handle, id.c_str(), nullptr, 0, &info)
            || !DiUninstallDevice(nullptr, list.handle, &info, 0, &reboot))
            return false;
        restart = reboot != FALSE;
        return true;
    }

    std::wstring recordedDevice() override {
        wchar_t text[MAX_DEVICE_ID_LEN]{};
        DWORD size = sizeof(text);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, recordKey, recordValue, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                         nullptr, text, &size) != ERROR_SUCCESS)
            return {};
        return text;
    }

    bool recordDevice(const std::wstring& id) override {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, recordKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                            nullptr, &key, nullptr) != ERROR_SUCCESS)
            return false;
        const bool saved = RegSetValueExW(key, recordValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(id.c_str()),
                                          static_cast<DWORD>((id.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        RegCloseKey(key);
        return saved;
    }

    void clearRecord() override {
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, recordKey, KEY_WOW64_64KEY, 0);
    }

    std::wstring waitForEndpoint(const std::wstring& id, int milliseconds) override {
        Com<IMMDeviceEnumerator> devicesOfWindows;
        if (!enumerator(devicesOfWindows)) return {};
        const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(milliseconds);
        do {
            Com<IMMDeviceCollection> list;
            UINT count = 0;
            if (SUCCEEDED(devicesOfWindows->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list.pointer)))
                list->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                Com<IMMDevice> device;
                LPWSTR endpoint = nullptr;
                if (FAILED(list->Item(i, &device.pointer)) || FAILED(device->GetId(&endpoint))) continue;
                const std::wstring found = endpoint;
                CoTaskMemFree(endpoint);
                if (endpointBelongsTo(found.c_str(), id)) return found;
            }
            Sleep(250);
        } while (GetTickCount64() < end);
        return {};
    }

    bool setVolume(const std::wstring& endpoint, float level) override {
        Com<IMMDeviceEnumerator> devicesOfWindows;
        Com<IMMDevice> device;
        Com<IAudioEndpointVolume> volume;
        return enumerator(devicesOfWindows)
               && SUCCEEDED(devicesOfWindows->GetDevice(endpoint.c_str(), &device.pointer))
               && SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, volume.put()))
               && SUCCEEDED(volume->SetMasterVolumeLevelScalar(level, nullptr));
    }

private:
    std::wstring path(const std::wstring& folder, const wchar_t* name) const {
        return (folder.empty() ? package : folder) + L"\\" + name;
    }

    const std::wstring package;
};

}

std::unique_ptr<Backend> makeWindowsBackend(std::wstring packageFolder) {
    return std::make_unique<WindowsBackend>(std::move(packageFolder));
}

}
