/*
FxSound
Copyright (C) 2025  FxSound LLC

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
#include <stdio.h>
#include "wtypes.h"

#include "codedefs.h"
#include "slout.h"
#include "pt_defs.h"
#include "reg.h"
#include "pstr.h"

#include "u_reg.h"
#include "ezRegistryOperations.h"

/*
 * FUNCTION: regCreateKeyWithKeyname_Dword_Wide()
 * DESCRIPTION:
 *
 *  Creates a registry key at the specified location with
 *  the keyname value set to the passed in dword value,
 */
int PT_DECLSPEC regCreateKeyWithKeyname_Dword_Wide(int i_key_class, 
																	wchar_t *wcp_keypath, 
																	wchar_t *wcp_keyname, 
																	unsigned long ul_setting)
{
	if (wcp_keyname == nullptr)
		return ERROR_INVALID_PARAMETER;
	return ez::registry::mutate(i_key_class, wcp_keypath, [&](const wchar_t* privateKey) {
		return ez::registry::withKey<HKEY>(
			[&](HKEY* key) { return RegCreateKeyExW(HKEY_CURRENT_USER, privateKey, 0,
				nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, key, nullptr); },
			[&](HKEY key) { return RegSetValueExW(key, wcp_keyname, 0, REG_DWORD,
				reinterpret_cast<const BYTE*>(&ul_setting), sizeof(ul_setting)); },
			RegCloseKey);
	});
}

/*
 * FUNCTION: regCreateKeyWithKeyname_String_Wide()
 * DESCRIPTION:
 *
 *  Creates a registry key at the specified location with
 *  the keyname value set to the passed in wide string value,
 */
int PT_DECLSPEC regCreateKeyWithKeyname_String_Wide(int i_key_class,
																	 wchar_t *wcp_keypath,
																	 wchar_t *wcp_keyname, 
													             wchar_t *wcp_data)
{
	if (wcp_keyname == nullptr || wcp_data == nullptr)
		return ERROR_INVALID_PARAMETER;
	return ez::registry::mutate(i_key_class, wcp_keypath, [&](const wchar_t* privateKey) {
		return ez::registry::withKey<HKEY>(
			[&](HKEY* key) { return RegCreateKeyExW(HKEY_CURRENT_USER, privateKey, 0,
				nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, key, nullptr); },
			[&](HKEY key) { return RegSetValueExW(key, wcp_keyname, 0,
				REG_SZ, reinterpret_cast<const BYTE*>(wcp_data), static_cast<DWORD>((wcslen(wcp_data) + 1) * sizeof(wchar_t))); },
			RegCloseKey);
	});
}

/*
 * FUNCTION: regReadKeyWithKeyname_String_Wide()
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
int PT_DECLSPEC regReadKeyWithKeyname_String_Wide(int i_key_class, 
																  wchar_t *wcp_subkey, 
																  wchar_t *wcp_keyname, 
																  int *ip_key_exists_flag, 
																  wchar_t *wcp_data, 
																  unsigned long ul_buffer_size)
{
	// EZ Sound: per-user engine state lives in its own registry branch.
	ez::registry::Remapped ez_remapped;
	wcp_subkey = ez_remapped.apply(i_key_class, wcp_subkey);

	HKEY hkey;
	int error_code;

	*ip_key_exists_flag = IS_FALSE;

	if ((wcp_subkey == NULL) || (wcp_keyname == NULL))
		return(NOT_OKAY);

	/* Try to open key. If key doesn't exist, function will return non-zero value */
   if (i_key_class == REG_CLASSES_ROOT)
	   error_code = RegOpenKeyExW(HKEY_CLASSES_ROOT, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey);
   else if (i_key_class == REG_LOCAL_MACHINE)
      error_code = RegOpenKeyExW(HKEY_LOCAL_MACHINE, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey);
   else if (i_key_class == REG_USERS)
      error_code = RegOpenKeyExW(HKEY_USERS, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey);  
   else if (i_key_class == REG_CURRENT_USER)
      error_code = RegOpenKeyExW(HKEY_CURRENT_USER, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey); 
	else
		return(NOT_OKAY);

	if (error_code != ERROR_SUCCESS)
		return ez::registry::missing(error_code) ? OKAY : error_code;

	const auto status = ez::registry::useKey(hkey,
		[&](HKEY hkey) { return RegQueryValueExW(hkey, wcp_keyname, 0, NULL, (unsigned char *)wcp_data, 
		                 &ul_buffer_size); },
		RegCloseKey);
	if (status != ERROR_SUCCESS)
		return ez::registry::missing(status) ? OKAY : status;

	*ip_key_exists_flag = IS_TRUE;

	return(OKAY);
}

/*
 * FUNCTION: regReadKeyWithKeyname_Dword_Wide()
 * DESCRIPTION:
 *
 *  If the passed in key location exists, the function reads it and
 *  sets the exists flag to one. If the key doesn't exist or is not
 *  accessible, the exists flag is set to zero. 
 *
 *  The passed passed i_key_class can be REG_CLASSES_ROOT, REG_LOCAL_MACHINE, etc.
 */
int PT_DECLSPEC regReadKeyWithKeyname_Dword_Wide(int i_key_class, 
																 wchar_t *wcp_subkey, 
																 wchar_t *wcp_keyname, 
																 int *ip_key_exists_flag, 
																 unsigned long *ulp_value)
{
	// EZ Sound: per-user engine state lives in its own registry branch.
	ez::registry::Remapped ez_remapped;
	wcp_subkey = ez_remapped.apply(i_key_class, wcp_subkey);

	HKEY hkey;
	int error_code;
	DWORD dw_type;
	unsigned long ul_size;

	*ip_key_exists_flag = IS_FALSE;

	if ((wcp_subkey == NULL) || (wcp_keyname == NULL))
		return(NOT_OKAY);

	/* Try to open key. If key doesn't exist, function will return non-zero value */
   if (i_key_class == REG_CLASSES_ROOT)
	   error_code = RegOpenKeyExW(HKEY_CLASSES_ROOT, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey);
   else if (i_key_class == REG_LOCAL_MACHINE)
      error_code = RegOpenKeyExW(HKEY_LOCAL_MACHINE, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey);
   else if (i_key_class == REG_USERS)
      error_code = RegOpenKeyExW(HKEY_USERS, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey);  
   else if (i_key_class == REG_CURRENT_USER)
      error_code = RegOpenKeyExW(HKEY_CURRENT_USER, wcp_subkey, 0, KEY_QUERY_VALUE, &hkey); 
	else
		return(NOT_OKAY);

	if (error_code != ERROR_SUCCESS)
		return ez::registry::missing(error_code) ? OKAY : error_code;

	ul_size = sizeof(unsigned long);
	const auto status = ez::registry::useKey(hkey,
		[&](HKEY hkey) { return RegQueryValueExW(hkey, wcp_keyname, 0, &dw_type, (LPBYTE)ulp_value, &ul_size); },
		RegCloseKey);
	if (status != ERROR_SUCCESS)
		return ez::registry::missing(status) ? OKAY : status;

	*ip_key_exists_flag = IS_TRUE;

	return(OKAY);
}
