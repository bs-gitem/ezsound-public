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
#include "codedefs.h"

/* Standard includes */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <stdio.h>
#include <math.h>

#include <mmreg.h>
#include <Mmdeviceapi.h>
#include <Audioclient.h>
#include <Functiondiscoverykeys_devpkey.h>
#include <endpointvolume.h>
#include <Propvarutil.h>

#include "slout.h"
#include "reg.h"
#include "mry.h"
#include "u_sndDevices.h"
#include "sndDevices.h"
#include "ptime.h"
#include "ezEndpointPolicy.h"
#include "ezRouteTrace.h"

/*
 * FUNCTION: sndDevicesImplementDeviceRules()
 */
int PT_DECLSPEC sndDevicesImplementDeviceRules(PT_HANDLE *hp_sndDevices, int *ip_resultFlag)
{
	struct sndDevicesHdlType *cast_handle;

	// An array of multiple w_char strings.
	wchar_t **wcpp_RealDeviceIDs;
	wchar_t userSelectedPlaybackID[PT_MAX_GENERIC_STRLEN]{};
	wchar_t wcp_trace_msg[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_formatted_time[PT_MAX_GENERIC_STRLEN];

	WAVEFORMATEX wfx;
	int numRealDevices;
	int playbackSamplingFrequency;
	int captureSamplingFrequency;
	int numCaptureChannels;
	int deviceIndex;
	int resultFlag;
	int i;

	int dfxNum = SND_DEVICES_DEVICE_NOT_PRESENT;

	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	SLOUT_FIRST_LINE(L"sndDevicesImplementDeviceRules() enters");

	*ip_resultFlag = SND_DEVICES_RULES_NOT_POSSIBLE;
	//  Get the ID's for all the real playback devices present prior to entering this function and finds DFX device and current default device.
	if( sndDevicesGetAllRealDeviceIDs(hp_sndDevices, &(wcpp_RealDeviceIDs), &numRealDevices) != OKAY )
		return(NOT_OKAY);

	if( numRealDevices <= 0 )
	{
		ez::trace::line(L"rules early-return: no real devices (numReal=%d)", numRealDevices);
		SLOUT_FIRST_LINE(L"sndDevicesImplementDeviceRules() :: no real devices, returning OKAY");
		return(OKAY);
	}

	dfxNum = cast_handle->dfxDeviceNum;

	//Check to see if the user has selected the playback device (EZ Sound writes it when the user selects an output).
	if( sndDeviceReadFromRegistry(hp_sndDevices, REG_CURRENT_USER, SND_DEVICES_REGISTRY_USER_SELECTED_PLAYBACK_WIDE, userSelectedPlaybackID) != OKAY )
		return(NOT_OKAY);
	ez::trace::line(L"rules stored user_selected=%ls numReal=%d dfxNum=%d", userSelectedPlaybackID, numRealDevices, dfxNum);
	// EZ Sound: select the playback device by its endpoint id (ezEndpointPolicy.h).
	// FxSound used the Windows default device as its main rule input here. A mixer
	// owns that default, and a per-app output rule changes what this process sees
	// as the default. On 2026-12-04 that put the engine output on a BEACN channel.
	{
		ez::endpoint::Candidate candidates[SND_DEVICES_MAX_NUM_DEVICES];
		int candidateDeviceNum[SND_DEVICES_MAX_NUM_DEVICES];
		int numCandidates = 0;

		for (i = 0; i < numRealDevices && numCandidates < SND_DEVICES_MAX_NUM_DEVICES; i++)
		{
			if (sndDevices_UtilsGetIndexFromID(hp_sndDevices, wcpp_RealDeviceIDs[i], &deviceIndex) != OKAY)
				return(NOT_OKAY);

			if (deviceIndex == SND_DEVICES_DEVICE_NOT_PRESENT)
				continue;

			candidates[numCandidates].id = cast_handle->pwszID[deviceIndex];
			candidates[numCandidates].friendlyName = cast_handle->deviceFriendlyName[deviceIndex];
			candidates[numCandidates].active = (cast_handle->deviceState[deviceIndex] == DEVICE_STATE_ACTIVE);
			candidates[numCandidates].isEngineCaptureEndpoint = (deviceIndex == dfxNum);
			candidates[numCandidates].supportsPlayback = (cast_handle->deviceNumChannel[deviceIndex] >= 2);
			candidates[numCandidates].driver = cast_handle->deviceIsSafeRender[deviceIndex]
				? ez::endpoint::Driver::other : ez::endpoint::Driver::unresolved;
			candidateDeviceNum[numCandidates] = deviceIndex;
			ez::trace::line(L"rules candidate idx=%d dev=%d id=%ls state=0x%lx ch=%d capture=%d", numCandidates, deviceIndex,
				cast_handle->pwszID[deviceIndex],
				(unsigned long)cast_handle->deviceState[deviceIndex], (int)cast_handle->deviceNumChannel[deviceIndex], (int)(deviceIndex == dfxNum));
			numCandidates++;
		}

		const auto choice = ez::endpoint::choose(candidates, numCandidates,
			userSelectedPlaybackID, nullptr, nullptr);
		ez::trace::line(L"rules choice.index=%d numCandidates=%d", choice.index, numCandidates);

		if (choice.index < 0)
		{
			ez::trace::line(L"rules early-return: no usable endpoint for stored id %ls", userSelectedPlaybackID);
			// No stored choice is usable. Do not guess: the user selects the output in EZ Sound.
			SLOUT_FIRST_LINE(L"sndDevicesImplementDeviceRules() :: no usable playback endpoint, user must select one");
			cast_handle->playbackDeviceNum = SND_DEVICES_DEVICE_NOT_PRESENT;
			*ip_resultFlag = SND_DEVICES_ASK_USER_SELECT_PLAYBACK_DEVICE;
			return(OKAY);
		}

		cast_handle->playbackDeviceNum = candidateDeviceNum[choice.index];
		ez::trace::line(L"rules playbackDeviceNum=%d id=%ls", cast_handle->playbackDeviceNum, cast_handle->pwszID[cast_handle->playbackDeviceNum]);
	}

	// If we were unable to assign a playback device, return SND_DEVICES_DEVICE_NOT_PRESENT
	if( cast_handle->playbackDeviceNum == SND_DEVICES_DEVICE_NOT_PRESENT )
	{
		ez::trace::line(L"rules early-return: playbackDeviceNum not present");
		*ip_resultFlag = SND_DEVICES_DEVICE_NOT_PRESENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_NOT_PRESENT);
	}

	cast_handle->pPlaybackDevice = cast_handle->pAllDevices[cast_handle->playbackDeviceNum];

	if( cast_handle->pPlaybackDevice == NULL )
	{
		ez::trace::line(L"rules early-return: pPlaybackDevice is null");
		return(NOT_OKAY);
	}

	if ((cast_handle->i_trace_on) && (cast_handle->slout_hdl))
	{
		if (ptimeGetDateAndTimeStr(wcp_formatted_time) != OKAY)
			return(NOT_OKAY);

		cast_handle->slout_hdl->Message_Wide(FIRST_LINE, L"sndDevicesImplementDeviceRules(): Writing Playback device to registry");
		swprintf(wcp_trace_msg, L"   Device: %s", cast_handle->pwszID[cast_handle->playbackDeviceNum]);
		cast_handle->slout_hdl->Message_Wide(FIRST_LINE, wcp_trace_msg);
		swprintf(wcp_trace_msg, L"   Timestamp: %s", wcp_formatted_time);
		cast_handle->slout_hdl->Message_Wide(FIRST_LINE, wcp_trace_msg);
	}

	// Write the selected playback device ID to the registry.
	if( sndDevicesWriteToRegistry(hp_sndDevices, REG_CURRENT_USER, SND_DEVICES_REGISTRY_MOST_RECENT_PLAYBACK_WIDE, cast_handle->pwszID[cast_handle->playbackDeviceNum]) != OKAY)
		return(NOT_OKAY);

	// Get the playback devices format and sampling frequency so we can select the correct DFX device for capture.
	if( sndDevicesGetFormatFromID(hp_sndDevices, cast_handle->pwszID[cast_handle->playbackDeviceNum], &wfx, &resultFlag) != OKAY )
		return(NOT_OKAY);

	if( resultFlag != SND_DEVICES_DEVICE_OPERATION_COMPLETED )
	{
		ez::trace::line(L"rules early-return: get format failed (flag=%d)", resultFlag);
		*ip_resultFlag = SND_DEVICES_DEVICE_GET_FORMAT_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_GET_FORMAT_FAILED);
	}

	cast_handle->wfxDfxProcessing = wfx;	// Initialize DFX processing format to match playback device format, sampling frequency will be corrected below.

	playbackSamplingFrequency = wfx.nSamplesPerSec;

	// Make sure the DFX device is valid.
	if( cast_handle->dfxDeviceNum == SND_DEVICES_DEVICE_NOT_PRESENT )
	{
		ez::trace::line(L"rules early-return: engine capture device not present");
		*ip_resultFlag = SND_DEVICES_DEVICE_NOT_PRESENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_NOT_PRESENT);
	}

	cast_handle->captureDeviceNum = cast_handle->dfxDeviceNum;

	numCaptureChannels = wfx.nChannels;

	// Restrict numCaptureChannels to supported values
	if( numCaptureChannels < SND_DEVICES_MIN_NUM_CHANS )
		numCaptureChannels = SND_DEVICES_MIN_NUM_CHANS;

	// In quad output case we will capture stereo and fill back channels with fronts
	if( numCaptureChannels == 4 )
		numCaptureChannels = 6;

	if( numCaptureChannels > SND_DEVICES_MAX_NUM_CHANS )
		numCaptureChannels = SND_DEVICES_MAX_NUM_CHANS;

	if( (playbackSamplingFrequency % 48000) == 0 )
	{
		captureSamplingFrequency = 48000;
		if( sndDevicesSetDfxDeviceSampleRateAndChannels(hp_sndDevices, SND_DEVICES_DFX_SAMP_FREQ_48, numCaptureChannels, &resultFlag) != OKAY )
			return(NOT_OKAY);
	}
	else
	{
		captureSamplingFrequency = 44100;
		if( sndDevicesSetDfxDeviceSampleRateAndChannels(hp_sndDevices, SND_DEVICES_DFX_SAMP_FREQ_44_1, numCaptureChannels, &resultFlag) != OKAY )
			return(NOT_OKAY);
	}

	if( resultFlag != SND_DEVICES_DEVICE_OPERATION_COMPLETED )
	{
		*ip_resultFlag = SND_DEVICES_PROPERTY_SET_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_PROPERTY_SET_FAILED);
	}

	cast_handle->wfxDfxProcessing.nSamplesPerSec = captureSamplingFrequency; // Correct DFX processing sampling freq.

	// EZ Sound does not make its virtual device the Windows default device.
	// The mixer sends its listening mix to that device by endpoint id.

	// Setup selected capture device.
	cast_handle->pCaptureDevice = cast_handle->pAllDevices[cast_handle->captureDeviceNum];

	if( cast_handle->pCaptureDevice == NULL )
	{
		*ip_resultFlag = SND_DEVICES_DEVICE_NOT_PRESENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_CAPTURE_DEVICE_IS_NULL);
	}

	if( (captureSamplingFrequency == 0) || (playbackSamplingFrequency == 0) )
	{
		cast_handle->upsampleRatio = 1;
	}
	else
		cast_handle->upsampleRatio = playbackSamplingFrequency/captureSamplingFrequency;

	*ip_resultFlag = SND_DEVICES_DEVICE_OPERATION_COMPLETED;

	SLOUT_FIRST_LINE(L"sndDevicesImplementDeviceRules() completes and returns OKAY");
	ez::trace::line(L"rules complete: output id=%ls", cast_handle->pwszID[cast_handle->playbackDeviceNum]);

	return(OKAY);
}
