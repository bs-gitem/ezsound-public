// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <windows.h>
#include <setupapi.h>
#include <cwchar>
#include <string>
#include <vector>

#include "EqualizerDriverCodes.h"

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "advapi32.lib")

// Read-only list of the present FxSound driver devices. Needs no administrator rights.
namespace ez::eqdriver {

struct Device {
    std::wstring id;        // device instance ID
    Version version{};      // zero when the device has no driver
};

inline constexpr GUID mediaClass{0x4d36e96c, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};

struct DeviceList {
    HDEVINFO handle;
    ~DeviceList() { if (handle != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(handle); }
};

// false = Windows could not give the list. That is not the same as an empty list.
inline bool listDevices(std::vector<Device>& found) {
    found.clear();
    DeviceList list{SetupDiGetClassDevsW(&mediaClass, nullptr, nullptr, DIGCF_PRESENT)};
    if (list.handle == INVALID_HANDLE_VALUE) return false;
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA info{sizeof(info)};
        if (!SetupDiEnumDeviceInfo(list.handle, index, &info)) return GetLastError() == ERROR_NO_MORE_ITEMS;
        wchar_t ids[1024]{};
        if (!SetupDiGetDeviceRegistryPropertyW(list.handle, &info, SPDRP_HARDWAREID, nullptr,
                reinterpret_cast<BYTE*>(ids), sizeof(ids) - 2 * sizeof(wchar_t), nullptr))
            continue;
        bool match = false;
        for (const wchar_t* at = ids; *at != L'\0'; at += wcslen(at) + 1)
            match = match || _wcsicmp(at, hardwareId) == 0;
        if (!match) continue;
        wchar_t instance[512]{};
        if (!SetupDiGetDeviceInstanceIdW(list.handle, &info, instance, 511, nullptr)) return false;
        Device device{instance, {}};
        const HKEY key = SetupDiOpenDevRegKey(list.handle, &info, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_QUERY_VALUE);
        if (key != INVALID_HANDLE_VALUE) {
            wchar_t text[64]{};
            DWORD size = sizeof(text) - sizeof(wchar_t);
            if (RegQueryValueExW(key, L"DriverVersion", nullptr, nullptr,
                    reinterpret_cast<BYTE*>(text), &size) == ERROR_SUCCESS)
                device.version = parseVersion(text);
            RegCloseKey(key);
        }
        found.push_back(device);
    }
}

}
