#pragma once

#include <wchar.h>
#ifdef _WIN32
#include <windows.h>
#include <cfgmgr32.h>
#include <string>
#pragma comment(lib, "Cfgmgr32.lib")
#endif

namespace ez { namespace endpoint {

enum class Driver { legacyDisplayName, unresolved, other, fxSound, beacn };

#ifdef _WIN32
inline Driver classifyDriver(const wchar_t* instance, const wchar_t* service)
{
	if (_wcsicmp(service, L"FXVAD") == 0 || _wcsnicmp(instance, L"ROOT\\FXVAD\\", 11) == 0)
		return Driver::fxSound;
	if (_wcsicmp(service, L"BEACNUsbAudio") == 0 || _wcsicmp(service, L"BEACNUsbAudioks") == 0)
		return Driver::beacn;
	for (const wchar_t* at = instance; *at != L'\0'; ++at)
	{
		constexpr wchar_t hardwareId[] = L"VID_33AE&PID_0007";
		constexpr size_t length = sizeof(hardwareId) / sizeof(wchar_t) - 1;
		if (_wcsnicmp(at, hardwareId, length) == 0 &&
			(at[length] == L'&' || at[length] == L'\\' || at[length] == L'\0'))
			return Driver::beacn;
	}
	return Driver::other;
}


inline Driver driverForWindowsEndpoint(const wchar_t* endpointId)
{
	std::wstring instance = L"SWD\\MMDEVAPI\\";
	instance += endpointId;
	DEVINST node;
	if (CM_Locate_DevNodeW(&node, &instance[0], CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
		return Driver::unresolved;

	bool foundDriver = false;
	for (int depth = 0; depth < 32; ++depth)
	{
		wchar_t id[MAX_DEVICE_ID_LEN]{};
		if (CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS)
			return Driver::unresolved;
		wchar_t service[MAX_DEVICE_ID_LEN]{};
		ULONG size = sizeof(service);
		ULONG type = 0;
		const auto property = CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_SERVICE,
			&type, service, &size, 0);
		if (property != CR_SUCCESS || type != REG_SZ || size >= sizeof(service))
			service[0] = L'\0';
		const auto driver = classifyDriver(id, service);
		if (driver != Driver::other)
			return driver;
		foundDriver = foundDriver || (depth > 0 && service[0] != L'\0');
		DEVINST parent;
		const auto parentStatus = CM_Get_Parent(&parent, node, 0);
		if (parentStatus == CR_NO_SUCH_DEVNODE)
			return foundDriver ? Driver::other : Driver::unresolved;
		if (parentStatus != CR_SUCCESS)
			break;
		node = parent;
	}
	return Driver::unresolved;
}
#endif

inline Driver routeDriver(const wchar_t* id)
{
#ifdef _WIN32
	constexpr wchar_t renderPrefix[] = L"{0.0.0.";
	if (id != nullptr && wcsncmp(id, renderPrefix, sizeof(renderPrefix) / sizeof(wchar_t) - 1) == 0)
		return driverForWindowsEndpoint(id);
#endif
	return Driver::legacyDisplayName;
}

}}
