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

/* dfxpSession.cpp */

#include "codedefs.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#include "u_dfxp.h" 

#include "dfxp.h"
#include "reg.h"
#include "ezRegistryNamespace.h"
#include "DfxSdk.h"
#include "mth.h"
#include "EZEdition.h"
#include "EZPublicDspSnapshot.h"
#include <cwchar>
#include <climits>

namespace
{
	constexpr const wchar_t* sessionKeys[] = {
		DFXP_REGISTRY_BYPASS_ALL_WIDE,
		DFXP_REGISTRY_BYPASS_FIDELITY_WIDE,
		DFXP_REGISTRY_BYPASS_AMBIENCE_WIDE,
		DFXP_REGISTRY_BYPASS_SURROUND_WIDE,
		DFXP_REGISTRY_BYPASS_DYNAMIC_BOOST_WIDE,
		DFXP_REGISTRY_BYPASS_BASS_BOOST_WIDE,
		DFXP_REGISTRY_BYPASS_HEADPHONE_WIDE,
		DFXP_REGISTRY_REMIX_BYPASS_ALL_WIDE,
		DFXP_REGISTRY_TEMPORARY_BYPASS_ALL_WIDE,
		DFXP_REGISTRY_DFX_TUNED_TRACK_PLAYING_WIDE,
		DFXP_REGISTRY_MODE_MUSIC_MODE_WIDE,
		DFXP_REGISTRY_VALUE_FIDELITY_WIDE,
		DFXP_REGISTRY_VALUE_AMBIENCE_WIDE,
		DFXP_REGISTRY_VALUE_SURROUND_WIDE,
		DFXP_REGISTRY_VALUE_DYNAMIC_BOOST_WIDE,
		DFXP_REGISTRY_VALUE_BASS_BOOST_WIDE
	};
	constexpr int missingSessionValue = INT_MIN;
	constexpr size_t musicMode = 10;
	static_assert(sizeof(sessionKeys) / sizeof(sessionKeys[0]) == ez::dsp::SessionSettings::count,
		"Session storage must cover every key");

	size_t sessionKeyIndex(const wchar_t* name)
	{
		for (size_t i = 0; i < ez::dsp::SessionSettings::count; ++i)
			if (name && std::wcscmp(sessionKeys[i], name) == 0)
				return i;
		return ez::dsp::SessionSettings::count;
	}
}

bool readDspSession(PT_HANDLE* handle, ez::dsp::SessionSettings& settings)
{
	for (size_t i = 0; i < settings.values.size(); ++i)
	{
		int value = missingSessionValue;
		if (dfxp_SessionReadIntegerValue(handle, const_cast<wchar_t*>(sessionKeys[i]),
			missingSessionValue, &value) != OKAY)
			return false;
		if (value != missingSessionValue)
		{
			if (i < musicMode)
				value = value != 0;
			else if ((i == musicMode && (value < 1 || value > 3)) ||
				(i > musicMode && (value < 0 || value > 127)))
				value = missingSessionValue;
		}
		settings.values[i] = value;
	}
	return true;
}

/*
 * FUNCTION: dfxp_SessionWriteIntegerValue() 
 * DESCRIPTION:
 *   Saves the passed integer session value in the registry.
 */
int dfxp_SessionWriteIntegerValue(PT_HANDLE *hp_dfxp, wchar_t *wcp_key_name, int i_value)
{
	struct dfxpHdlType *cast_handle;
	wchar_t wcp_key_value[DFXP_REGISTRY_BUFFER_LENGTH];
	wchar_t wcp_full_key_path[PT_MAX_PATH_STRLEN];

	cast_handle = (struct dfxpHdlType *)(hp_dfxp);

	if (cast_handle == NULL)
		return(OKAY);
	if (cast_handle->audioSession)
	{
		const auto key = sessionKeyIndex(wcp_key_name);
		if (key == ez::dsp::SessionSettings::count)
			return NOT_OKAY;
		cast_handle->audioSession->values[key] = i_value;
		return OKAY;
	}
/*
	if (cast_handle->trace.mode)
	   (cast_handle->slout1)->Message_Wide(FIRST_LINE, L"dfxp_SessionWriteIntegerValue: Entered");
*/
   if (!(cast_handle->fully_initialized))
		return(OKAY);
		
	if (cast_handle->vendor_code == 0)
      return(OKAY);

	swprintf(wcp_full_key_path, L"%s\\%s\\%d\\%d\\%s\\%s", 
									ez::registry::kPrivateRoot,
									cast_handle->wcp_product_name, 
									cast_handle->major_version,
		                     cast_handle->vendor_code, 
									DFXP_REGISTRY_LASTUSED_WIDE, 
									wcp_key_name);
	
	swprintf(wcp_key_value, L"%d", i_value);
/*
	if (cast_handle->trace.mode)
	{
		swprintf(cast_handle->wcp_msg1, L"dfxp_SessionWriteIntegerValue: Calling regCreateKey(%s, %s)", wcp_full_key_path, wcp_key_value);
	   (cast_handle->slout1)->Message_Wide(FIRST_LINE, cast_handle->wcp_msg1);
	}
*/
	if (regCreateKey_Wide(REG_CURRENT_USER, wcp_full_key_path, wcp_key_value) != OKAY)
	   return(NOT_OKAY);
/*
	if (cast_handle->trace.mode)
	   (cast_handle->slout1)->Message_Wide(FIRST_LINE, L"dfxp_SessionWriteIntegerValue: Success");
*/
	return(OKAY);
}

/*
 * FUNCTION: dfxp_SessionReadIntegerValue() 
 * DESCRIPTION:
 *   Reads the session integer value from the registry.
 *
 *   If the last session info does not exist or if this is the first time
 *   run since installation, set to the default values.
 */
int dfxp_SessionReadIntegerValue(PT_HANDLE *hp_dfxp, wchar_t *wcp_key_name, int i_default_value, int *ip_value)
{
	struct dfxpHdlType *cast_handle;

	wchar_t wcp_key_value[DFXP_REGISTRY_BUFFER_LENGTH];
	wchar_t wcp_full_key_path[PT_MAX_PATH_STRLEN];
	int key_exists;
	int use_default;
   int is_long;

	cast_handle = (struct dfxpHdlType *)(hp_dfxp);

	if (cast_handle == NULL)
		return(OKAY);
	if (cast_handle->audioSession)
	{
		const auto key = sessionKeyIndex(wcp_key_name);
		if (key == ez::dsp::SessionSettings::count)
			return NOT_OKAY;
		const auto value = cast_handle->audioSession->values[key];
		*ip_value = value == missingSessionValue ? i_default_value : value;
		return OKAY;
	}

	if (wcp_key_name == NULL)
		return(NOT_OKAY);

	/* If vendor code is 0, then just use the default value */
	if (cast_handle->vendor_code == 0)
	{
		*ip_value = i_default_value;
      return(OKAY);
	}

	/* Create the registry full path */
	swprintf(wcp_full_key_path, L"%s\\%s\\%d\\%d\\%s\\%s", 
									ez::registry::kPrivateRoot,
									cast_handle->wcp_product_name, 
									cast_handle->major_version,
									cast_handle->vendor_code,
		                     DFXP_REGISTRY_LASTUSED_WIDE, 
									wcp_key_name);

	if (regReadKey_Wide(REG_CURRENT_USER, wcp_full_key_path, &key_exists, wcp_key_value,
	   (unsigned long)DFXP_REGISTRY_BUFFER_LENGTH) != OKAY)
	      return(NOT_OKAY);

	use_default = IS_TRUE;

	if (key_exists)
   {
		if (mthIsLong_Wide(wcp_key_value, &is_long) != OKAY)
			return(NOT_OKAY);
		if (is_long)
			use_default = IS_FALSE;
	}

	if (use_default)
		*ip_value = i_default_value;
	else
		*ip_value = _wtoi(wcp_key_value);

	return(OKAY);		                        
}

/*
 * FUNCTION: dfxp_SessionWriteRealValue() 
 * DESCRIPTION:
 *   Saves the passed real session value in the registry.
 */
int dfxp_SessionWriteRealValue(PT_HANDLE *hp_dfxp, wchar_t *wcp_key_name, realtype r_value)
{
	struct dfxpHdlType *cast_handle;
	wchar_t wcp_key_value[DFXP_REGISTRY_BUFFER_LENGTH];
	wchar_t wcp_full_key_path[PT_MAX_PATH_STRLEN];

	cast_handle = (struct dfxpHdlType *)(hp_dfxp);

	if (cast_handle == NULL)
		return(OKAY);
	if (cast_handle->audioSession)
		return NOT_OKAY;

	if (cast_handle->vendor_code == 0)
      return(OKAY);

	swprintf(wcp_full_key_path, L"%s\\%s\\%d\\%d\\%s\\%s", 
									ez::registry::kPrivateRoot,
									cast_handle->wcp_product_name, 
									cast_handle->major_version,
		                     cast_handle->vendor_code, 
									DFXP_REGISTRY_LASTUSED_WIDE, 
									wcp_key_name);
	
	swprintf(wcp_key_value, L"%.2f", r_value);

	if (regCreateKey_Wide(REG_CURRENT_USER, wcp_full_key_path, wcp_key_value) != OKAY)
	   return(NOT_OKAY);

	return(OKAY);
}

/*
 * FUNCTION: dfxp_SessionReadRealValue() 
 * DESCRIPTION:
 *   Reads the session real value from the registry.
 *
 *   If the last session info does not exist or if this is the first time
 *   run since installation, set to the default values.
 */
int dfxp_SessionReadRealValue(PT_HANDLE *hp_dfxp, wchar_t *wcp_key_name, realtype r_default_value, realtype *rp_value)
{
	struct dfxpHdlType *cast_handle;

	wchar_t wcp_key_value[DFXP_REGISTRY_BUFFER_LENGTH];
	wchar_t wcp_full_key_path[PT_MAX_PATH_STRLEN];
	int key_exists;
	int use_default;

	cast_handle = (struct dfxpHdlType *)(hp_dfxp);

	if (cast_handle == NULL)
		return(OKAY);
	if (cast_handle->audioSession)
		return NOT_OKAY;

	if (wcp_key_name == NULL)
		return(NOT_OKAY);

	/* If vendor code is 0, then just use the default value */
	if (cast_handle->vendor_code == 0)
	{
		*rp_value = r_default_value;
      return(OKAY);
	}

	/* Create the registry full path */
	swprintf(wcp_full_key_path, L"%s\\%s\\%d\\%d\\%s\\%s", 
									ez::registry::kPrivateRoot,
									cast_handle->wcp_product_name, 
									cast_handle->major_version,
									cast_handle->vendor_code,
		                     DFXP_REGISTRY_LASTUSED_WIDE, 
									wcp_key_name);

	if (regReadKey_Wide(REG_CURRENT_USER, wcp_full_key_path, &key_exists, wcp_key_value,
	   (unsigned long)DFXP_REGISTRY_BUFFER_LENGTH) != OKAY)
	      return(NOT_OKAY);

	use_default = IS_TRUE;

	if (key_exists)
   {
		if (wcslen(wcp_key_value) > 0)
			use_default = IS_FALSE;
	}

	if (use_default)
		*rp_value = r_default_value;
	else
		*rp_value = (realtype)_wtof(wcp_key_value);

	return(OKAY);		                        
}
