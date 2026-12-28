/*
FxSound
Copyright (C) 2025  FxSound LLC

Contributors:
	www.theremino.com (2025)

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#include "codedefs.h"

#include <stdio.h>
#include "wtypes.h"

#include "slout.h"
#include "pt_defs.h"
#include "reg.h"
#include "pstr.h"
#include "operatingSystem.h"

#define DEF_GLOBAL
#include "u_reg.h"
#include "ezRegistryOperations.h"

/*
 * FUNCTION: regReadRegisteredOwner()
 * DESCRIPTION:
 *
 *  Ansi version of regReadRegisteredOwner_Wide()
 */
int PT_DECLSPEC regReadRegisteredOwner(char *cp_reg_owner, int i_length)
{
	wchar_t wcp_reg_owner[PT_MAX_GENERIC_STRLEN];

	if (regReadRegisteredOwner_Wide(wcp_reg_owner, PT_MAX_GENERIC_STRLEN) != OKAY)
		return(NOT_OKAY);

	/* Create ansi version of owner */
	if (pstrConvertWideCharStringToAnsiCharString(wcp_reg_owner, cp_reg_owner, i_length) != OKAY)
		return(NOT_OKAY);

	return(OKAY);
}

/*
 * FUNCTION: regReadRegisteredOwner_Wide()
 * DESCRIPTION:
 *
 *  Read the "Registered Owner" for this machine.
 *  and pass it back.  Stuffs it in the passed buffer.
 */
int PT_DECLSPEC regReadRegisteredOwner_Wide(wchar_t *wcp_reg_owner, int i_length)
{
	HKEY hKeyRegOwner;
	DWORD dwBufferSize;
	wchar_t wcp_current_version_path[PT_MAX_PATH_STRLEN];
	int is_wow64;
	REGSAM samDesired;

	swprintf(wcp_reg_owner, L"%s", REG_REGISTERED_OWNER_DEFAULT_VALUE_WIDE);

	swprintf(wcp_current_version_path, L"%s", REG_WIN_NT_CURRENT_VERSION_PATH_WIDE);

	/* 
	 * Check if this is a WOW64 process (32bit app running on a 64bit machine).  If so, we
	 * want to read from the 64bit registry for consistancy).
	 */
	if (operatingSystemIsWow64(&is_wow64) != OKAY)
		return(NOT_OKAY);

	samDesired = KEY_READ;
	if (is_wow64)
		 samDesired = samDesired | KEY_WOW64_64KEY;

	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, wcp_current_version_path,
			             0, samDesired, &hKeyRegOwner) != ERROR_SUCCESS)
		return(NOT_OKAY);

	dwBufferSize = i_length;

	/* On some Windows 10 32-bit versions, there is no RegisterdOwner key */
	const auto status = ez::registry::useKey(hKeyRegOwner,
		[&](HKEY hKeyRegOwner) { return RegQueryValueExW(hKeyRegOwner, REG_REGISTERED_OWNER_KEYNAME_WIDE,
	      NULL, NULL,  (LPBYTE)wcp_reg_owner, &dwBufferSize); },
		RegCloseKey);
	if (status != ERROR_SUCCESS)
		return status;

	return(OKAY);
}

/*
 * FUNCTION: regRemoveKey()
 * DESCRIPTION:
 *
 *  Ansi version of regRemoveKey_Wide() 
 */
int PT_DECLSPEC regRemoveKey(int i_key_class, char *cp_keyname)
{
	wchar_t wcp_keyname[PT_MAX_GENERIC_STRLEN];

	/* Create wide version of params */
	if (pstrConvertToWideCharString(cp_keyname, wcp_keyname, PT_MAX_GENERIC_STRLEN) != OKAY)
		return(NOT_OKAY);

	return regRemoveKey_Wide(i_key_class, wcp_keyname);
}

/*
 * FUNCTION: regRemoveKey_Wide()
 * DESCRIPTION:
 *
 *  Deletes the passed registry key.  
 */
int PT_DECLSPEC regRemoveKey_Wide(int i_key_class, wchar_t *wcp_keyname)
{
	return ez::registry::mutate(i_key_class, wcp_keyname,
		[](const wchar_t* path) { return RegDeleteKeyW(HKEY_CURRENT_USER, path); });
} 

/*
 * FUNCTION: regCreateKey()
 * DESCRIPTION:
 *
 *  Ansi version of regCreateKey_Wide()
 */
int PT_DECLSPEC regCreateKey(int i_key_class, char *cp_keyname, char *cp_data)
{
	wchar_t wcp_keyname[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_data[PT_MAX_GENERIC_STRLEN];

	/* Create wide version of params */
	if (pstrConvertToWideCharString(cp_keyname, wcp_keyname, PT_MAX_GENERIC_STRLEN) != OKAY)
		return(NOT_OKAY);
	if (pstrConvertToWideCharString(cp_data, wcp_data, PT_MAX_GENERIC_STRLEN) != OKAY)
		return(NOT_OKAY);

	return regCreateKey_Wide(i_key_class, wcp_keyname, wcp_data);
}

/*
 * FUNCTION: regCreateKey_Wide()
 * DESCRIPTION:
 *
 *  Creates a registry key at the specified location with
 *  the "default" value set to the passed in string value,
 */
int PT_DECLSPEC regCreateKey_Wide(int i_key_class, wchar_t *wcp_keyname, wchar_t *wcp_data)
{
	if (wcp_data == nullptr)
		return ERROR_INVALID_PARAMETER;
	return ez::registry::mutate(i_key_class, wcp_keyname, [&](const wchar_t* privateKey) {
		return ez::registry::withKey<HKEY>(
			[&](HKEY* key) { return RegCreateKeyExW(HKEY_CURRENT_USER, privateKey, 0,
				nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, key, nullptr); },
			[&](HKEY key) { return RegSetValueExW(key, nullptr, 0,
				REG_SZ, reinterpret_cast<const BYTE*>(wcp_data), static_cast<DWORD>((wcslen(wcp_data) + 1) * sizeof(wchar_t))); },
			RegCloseKey);
	});
}

/*
 * FUNCTION: regReadKey_Wide()
 * DESCRIPTION:
 *
 *  Ansi version of regReadKey_Wide()
 */
int PT_DECLSPEC regReadKey(int i_key_class, char *cp_keyname, 
									int *ip_key_exists_flag, char *cp_data,
									unsigned long ul_buffer_size)
{
	wchar_t wcp_keyname[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_data[PT_MAX_GENERIC_STRLEN];

	/* Create wide version of keyname */
	if (pstrConvertToWideCharString(cp_keyname, wcp_keyname, PT_MAX_GENERIC_STRLEN) != OKAY)
		return(NOT_OKAY);

	if (regReadKey_Wide(i_key_class, wcp_keyname, ip_key_exists_flag, 
							  wcp_data, PT_MAX_GENERIC_STRLEN) != OKAY)
		return(NOT_OKAY);

	/* Convert wide data to ansi */
	if (*ip_key_exists_flag == IS_TRUE) {
		if (pstrConvertWideCharStringToAnsiCharString(wcp_data, cp_data, (int)ul_buffer_size) != OKAY)
			return(NOT_OKAY);
	}
	
	return(OKAY);
}

/*
 * FUNCTION: regReadKey_Wide()
 * DESCRIPTION:
 *
 *  If the passed in key location exists, the function reads it and
 *  sets the exists flag to one. If the key doesn't exist or is not
 *  accessible, the exists flag is set to zero. 
 *
 *  The passed passed i_key_class can be REG_CLASSES_ROOT, REG_LOCAL_MACHINE, etc.
 *
 *  The passed l_buffer_size must be the size that the cp_data was allocated at.
 */
int PT_DECLSPEC regReadKey_Wide(int i_key_class, wchar_t *wcp_keyname, 
									int *ip_key_exists_flag, wchar_t *wcp_data,
									unsigned long ul_buffer_size)
{
	// EZ Sound: per-user engine state lives in its own registry branch.
	ez::registry::Remapped ez_remapped;
	wcp_keyname = ez_remapped.apply(i_key_class, wcp_keyname);

	HKEY hkey;
	int error_code;

	*ip_key_exists_flag = IS_FALSE;

	if (wcp_keyname == NULL)
		return(NOT_OKAY);

	/* Try to open key. If key doesn't exist, function will return non-zero value */
   if (i_key_class == REG_CLASSES_ROOT)
	   error_code = RegOpenKeyExW(HKEY_CLASSES_ROOT, wcp_keyname, 0, KEY_QUERY_VALUE, &hkey);
   else if (i_key_class == REG_LOCAL_MACHINE)
      error_code = RegOpenKeyExW(HKEY_LOCAL_MACHINE, wcp_keyname, 0, KEY_QUERY_VALUE, &hkey);
   else if (i_key_class == REG_USERS)
      error_code = RegOpenKeyExW(HKEY_USERS, wcp_keyname, 0, KEY_QUERY_VALUE, &hkey);  
   else if (i_key_class == REG_CURRENT_USER)
      error_code = RegOpenKeyExW(HKEY_CURRENT_USER, wcp_keyname, 0, KEY_QUERY_VALUE, &hkey); 
	else
		return(NOT_OKAY);

	if (error_code != ERROR_SUCCESS)
		return ez::registry::missing(error_code) ? OKAY : error_code;

	/* 
	 * "" recovers "default value" 
	 * If it fails, set the flag to doesn't exist and return.
	 */
	const auto status = ez::registry::useKey(hkey,
		[&](HKEY hkey) { return RegQueryValueExW(hkey, L"", 0, NULL, (unsigned char *)wcp_data, 
		                 &ul_buffer_size); },
		RegCloseKey);
	if (status != ERROR_SUCCESS)
		return ez::registry::missing(status) ? OKAY : status;

	*ip_key_exists_flag = IS_TRUE;

	return(OKAY);
}

/*
* FUNCTION: regCreateKeyTest_Wide()
* DESCRIPTION:
*
*  Test if the machine can successfully Creates a registry key at the specified location with
*  the "default" value set to the passed in string value.
*
*  NOTE: If the write fails, it does not return NOT_OKAY.  Instead it passes back the success flag.
*/
int PT_DECLSPEC regCreateKeyTest_Wide(int i_key_class, wchar_t *wcp_keyname, wchar_t *wcp_data, int *ip_success_flag)
{
	if (ip_success_flag == nullptr)
		return ERROR_INVALID_PARAMETER;
	const int status = regCreateKey_Wide(i_key_class, wcp_keyname, wcp_data);
	*ip_success_flag = status == OKAY;
	return status;
}
