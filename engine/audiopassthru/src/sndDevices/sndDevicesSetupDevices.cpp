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

// This is the include file for the "hidden" IPolicyConfig MS functions.
#include "PolicyConfig.h"

#include "slout.h"
#include "reg.h"
#include "mry.h"
#include "operatingSystem.h"
#include "u_sndDevices.h"
#include "sndDevices.h"
#include "ezRouteTrace.h"
#include "ezAudioOperations.h"
#include "ezStateJournal.h"
#include "ezRegistryOperations.h"
#include <wrl/client.h>

namespace {
HRESULT assignBufferEvent(IAudioClient& stream, HANDLE& event)
{
    event = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if (!event) return HRESULT_FROM_WIN32(GetLastError());
    const auto result = stream.SetEventHandle(event);
    if (FAILED(result)) {
        CloseHandle(event);
        event = nullptr;
    }
    return result;
}
}

/*
 * FUNCTION: sndDevicesInitialSetupCaptureDevice()
 * Does non-format dependent setup of the capture device.
 */
int PT_DECLSPEC sndDevicesInitialSetupCaptureDevice(PT_HANDLE *hp_sndDevices, int *ip_status)
{
	struct sndDevicesHdlType *cast_handle;
	WAVEFORMATEX *pwfx;
	HRESULT hr;
    
	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if(cast_handle == NULL)
		return(NOT_OKAY);

	*ip_status = SND_DEVICES_DEVICE_OPERATION_COMPLETED;

	if( cast_handle->numRealDevices == 0 )
	{
		*ip_status = SND_DEVICES_DEVICE_NOT_PRESENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_NOT_PRESENT);
	}

	// Setup capture device if it was opened.
	if( cast_handle->pCaptureDevice == NULL )
	{
		*ip_status = SND_DEVICES_CAPTURE_DEVICE_IS_NULL;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_CAPTURE_DEVICE_IS_NULL);
	}

	// Activate capture device for audio.
	hr = cast_handle->pCaptureDevice->Activate(cast_handle->IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&cast_handle->pAudioClientCapture);
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_DEVICE_ACTIVATION_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_ACTIVATION_FAILED);
	}

	if( cast_handle->pAudioClientCapture == NULL )
	{
		*ip_status = SND_DEVICES_NULL_CAPTURE_CLIENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_CAPTURE_CLIENT);
	}

	if( cast_handle->initializationMode == SND_DEVICES_INIT_FOR_PROCESSING )
	{
		// Activate capture device for volume control.
		hr = cast_handle->pCaptureDevice->Activate(cast_handle->IID_IAudioEndpointVolume, CLSCTX_ALL, NULL, (void**)&(cast_handle->pEndptVolCapture) );
		if (FAILED(hr))
		{
			*ip_status = SND_DEVICES_DEVICE_ACTIVATION_FAILED;
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_ACTIVATION_FAILED);
		}

		if( cast_handle->pEndptVolCapture == NULL )
		{
			*ip_status = SND_DEVICES_NULL_VOLUME_ENDPOINT;
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_VOLUME_ENDPOINT);
		}

		// Setup capture device volume control callback
		hr = cast_handle->pEndptVolCapture->RegisterControlChangeNotify( (IAudioEndpointVolumeCallback*)&(cast_handle->EPVolEventsCapture) );
		if (FAILED(hr))
		{
			cast_handle->pEndptVolCapture->Release();
			cast_handle->pEndptVolCapture = NULL;
			*ip_status = SND_DEVICES_REGISTER_FAILED;
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_REGISTER_FAILED);
		}
	}

	// PTNOTE - Retrieves format of captured stream, will always be the current setting of the sound card, with
	// the exception that the signal format appears to always be 32 bit float.
	// This apparently allocates space and modified the pointer to point to that new space.
	pwfx = NULL;
	hr = cast_handle->pAudioClientCapture->GetMixFormat(&pwfx);
	if (FAILED(hr) || pwfx == NULL)
	{
		*ip_status = SND_DEVICES_DEVICE_GET_FORMAT_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_GET_FORMAT_FAILED);
	}

	cast_handle->wfxCapture = *pwfx;
	CoTaskMemFree(pwfx);

	return(OKAY);
}

/*
 * FUNCTION: sndDevicesFinalSetupCaptureDevice()
 * Does final format dependent setup of the capture device.
 */
int PT_DECLSPEC sndDevicesFinalSetupCaptureDevice(PT_HANDLE *hp_sndDevices, int *ip_status)
{
	struct sndDevicesHdlType *cast_handle;
	WAVEFORMATEX *pwfx;
	DWORD StreamFlags;
	unsigned int procInfo;
	int numCores;
	HRESULT hr;
    
	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	*ip_status = SND_DEVICES_DEVICE_OPERATION_COMPLETED;

	if( cast_handle->numRealDevices == 0 )
	{
		*ip_status = SND_DEVICES_DEVICE_NOT_PRESENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_NOT_PRESENT);
	}

	if( cast_handle->pAudioClientCapture == NULL )
	{
		*ip_status = SND_DEVICES_CAPTURE_DEVICE_IS_NULL;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_CAPTURE_DEVICE_IS_NULL);
	}

	// Get the current OS
	if( operatingSystemGetSystemProperties(&procInfo, &numCores) != OKAY )
		return(NOT_OKAY);

	// The volume control hide flag can only be used on Win7.
	if( procInfo & OPERATING_SYSTEM_VISTA )
		StreamFlags = AUDCLNT_STREAMFLAGS_LOOPBACK;
	else
		// The AUDCLNT_SESSIONFLAGS_DISPLAY_HIDE flag hides extra occurences of our volume control in Mixer dialog.
		StreamFlags = AUDCLNT_STREAMFLAGS_LOOPBACK|AUDCLNT_SESSIONFLAGS_DISPLAY_HIDE;

	// For some reason next call won't take our copied version of this format, likely its expecting WAVEFORMATEXTENSIBLE
	pwfx = NULL;
	hr = cast_handle->pAudioClientCapture->GetMixFormat(&pwfx);
	if (FAILED(hr) || pwfx == NULL)
	{
		*ip_status = SND_DEVICES_DEVICE_GET_FORMAT_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_GET_FORMAT_FAILED);
	}

	// The buffers and the DSP conversion were sized from the format read at setup time.
	// Refuse a different layout, or a non-float mix, instead of reading it with stale indexing.
	const bool captureLayoutKept = ez::audio::sameFrameLayout(cast_handle->wfxCapture, *pwfx) && ez::audio::isFloatMixFormat(pwfx);
	if (!captureLayoutKept)
	{
		CoTaskMemFree(pwfx);
		*ip_status = SND_DEVICES_DEVICE_INIT_PROP_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_INIT_PROP_FAILED);
	}

	// Event-driven loopback is supported by the Windows 10/11 release target.
	// Shared event mode takes duration 0 and periodicity 0. One call, no retry: a failed Initialize leaves this client unusable.
	StreamFlags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
	hr = ez::audio::initializeSharedEvent(*cast_handle->pAudioClientCapture, AUDCLNT_SHAREMODE_SHARED, StreamFlags, pwfx);
	ez::trace::line(L"setup.final capture Initialize hr=0x%08lx flags=0x%08lx", (unsigned long)hr, (unsigned long)StreamFlags);
	CoTaskMemFree(pwfx);
	if (SUCCEEDED(hr)) hr=assignBufferEvent(*cast_handle->pAudioClientCapture,cast_handle->captureReady);
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_DEVICE_INIT_PROP_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_INIT_PROP_FAILED);
	}

	// Get the size of the allocated buffer, this is in sample sets, which they call frames.
	hr = cast_handle->pAudioClientCapture->GetBufferSize(&(cast_handle->bufferFrameSizeCapture));
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_GET_BUFFER_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GET_BUFFER_FAILED);
	}

	// Request and setup the capture service.
	hr = cast_handle->pAudioClientCapture->GetService(cast_handle->IID_IAudioCaptureClient, (void**)&cast_handle->pAudioCaptureLoopback);
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_GET_SERVICE_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GET_SERVICE_FAILED);
	}

	if( cast_handle->pAudioCaptureLoopback == NULL )
	{
		*ip_status = SND_DEVICES_NULL_LOOPBACK_CLIENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_LOOPBACK_CLIENT);
	}

	// Calculate the actual duration of the allocated capture buffer, in REF TIME tics.
	cast_handle->hnsActualDurationCapture = (REFERENCE_TIME)((double)SND_DEVICES_REFTIMES_PER_SEC * (double)cast_handle->bufferFrameSizeCapture / (double)cast_handle->wfxCapture.nSamplesPerSec);

	return(OKAY);
}

namespace {
using PlaybackSnapshot = ez::state::PlaybackSnapshot<PT_MAX_GENERIC_STRLEN>;
constexpr wchar_t recoveryKey[] = L"SOFTWARE\\DFX\\13\\23\\devices\\playback_recovery_v1";

LSTATUS savePlaybackSnapshot(const PlaybackSnapshot& snapshot)
{
	return ez::registry::mutate(REG_CURRENT_USER, recoveryKey, [&](const wchar_t* path) {
		return ez::registry::withKey<HKEY>(
			[&](HKEY* key) { return RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr,
				REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, key, nullptr); },
			[&](HKEY key) { return RegSetValueExW(key, nullptr, 0, REG_BINARY,
				reinterpret_cast<const BYTE*>(&snapshot), sizeof(snapshot)); },
			RegCloseKey);
	});
}

LSTATUS readPlaybackSnapshot(PlaybackSnapshot& snapshot)
{
	const auto path = ez::registry::privatePath(REG_CURRENT_USER, recoveryKey);
	DWORD size = sizeof(snapshot);
	const auto status = RegGetValueW(HKEY_CURRENT_USER, path.c_str(), nullptr,
		RRF_RT_REG_BINARY, nullptr, &snapshot, &size);
	if (status == ERROR_SUCCESS && (size != sizeof(snapshot) || !snapshot.valid()))
		return ERROR_INVALID_DATA;
	return status;
}

LSTATUS clearPlaybackSnapshot()
{
	// Clear only after the original settings have been restored successfully.
	const auto status = ez::registry::mutate(REG_CURRENT_USER, recoveryKey,
		[](const wchar_t* path) { return RegDeleteKeyW(HKEY_CURRENT_USER, path); });
	return ez::registry::missing(status) ? ERROR_SUCCESS : status;
}

HRESULT rememberPlayback(sndDevicesHdlType* handle, const wchar_t* deviceId, float volume, BOOL mute)
{
	PlaybackSnapshot snapshot{};
	if (wcscpy_s(snapshot.endpoint, deviceId) != 0)
		return E_INVALIDARG;
	snapshot.volume = volume;
	snapshot.muted = mute ? 1 : 0;
	if (!snapshot.valid())
		return E_INVALIDARG;
	const auto result = savePlaybackSnapshot(snapshot);
	if (result != ERROR_SUCCESS)
		return HRESULT_FROM_WIN32(result);
	if (deviceId != handle->savedPlaybackDeviceID)
		wcscpy_s(handle->savedPlaybackDeviceID, deviceId);
	handle->savedPlaybackVolume = volume;
	handle->savedPlaybackMute = mute;
	handle->playbackSettingsAreSaved = TRUE;
	return S_OK;
}
}

HRESULT sndDevicesUpdatePlaybackSnapshot(sndDevicesHdlType* handle, float volume, BOOL mute)
{
	std::lock_guard<std::mutex> lock(handle->playbackSettingsMutex);
	if (handle->ignoreVolumeCallbacks || !handle->playbackSettingsAreSaved)
		return S_OK;
	// Only the output of the last complete attach. During a change the record already names the next output.
	if (wcscmp(handle->savedPlaybackDeviceID, handle->attachedPlaybackDeviceID) != 0)
		return S_OK;
	return rememberPlayback(handle, handle->savedPlaybackDeviceID, volume, mute);
}

HRESULT sndDevicesRestorePlaybackSettings(sndDevicesHdlType* handle)
{
	std::lock_guard<std::mutex> lock(handle->playbackSettingsMutex);
	PlaybackSnapshot snapshot{};
	const auto loaded = readPlaybackSnapshot(snapshot);
	if (ez::registry::missing(loaded))
		return S_OK;
	if (loaded != ERROR_SUCCESS)
		return HRESULT_FROM_WIN32(loaded);

	const auto updated = ez::state::restorePending(
		[&]() -> HRESULT {
			Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
			auto result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
				IID_PPV_ARGS(enumerator.GetAddressOf()));
			if (FAILED(result))
				return result;
			Microsoft::WRL::ComPtr<IMMDevice> endpoint;
			result = enumerator->GetDevice(snapshot.endpoint, endpoint.GetAddressOf());
			// A removed output must not block the start. S_OK drops its record on purpose, so no later
			// output overwrites it. It comes back with the level Windows kept: the last one in use.
			if (result == HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
				return S_OK;
			if (FAILED(result))
				return result;
			DWORD state = 0;
			result = endpoint->GetState(&state);
			if (FAILED(result))
				return result;
			if (state != DEVICE_STATE_ACTIVE)
				return S_OK;
			Microsoft::WRL::ComPtr<IAudioEndpointVolume> controls;
			result = endpoint->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
				reinterpret_cast<void**>(controls.GetAddressOf()));
			if (FAILED(result) || !controls)
				return FAILED(result) ? result : E_NOINTERFACE;
			// Letting go never makes the output louder: the lower level wins, and a mute stays.
			float present = 0.0f;
			BOOL muted = FALSE;
			result = controls->GetMasterVolumeLevelScalar(&present);
			if (SUCCEEDED(result))
				result = controls->GetMute(&muted);
			if (FAILED(result))
				return result;
			if (present < snapshot.volume)
				snapshot.volume = present;
			if (muted)
				snapshot.muted = 1;
			const auto volume = controls->SetMasterVolumeLevelScalar(snapshot.volume, &handle->guidThisApplication);
			const auto mute = controls->SetMute(snapshot.muted, &handle->guidThisApplication);
			return FAILED(volume) ? volume : mute;
		},
		[]() -> HRESULT { return HRESULT_FROM_WIN32(clearPlaybackSnapshot()); });
	if (SUCCEEDED(updated))
		handle->playbackSettingsAreSaved = FALSE;
	return updated;
}

/*
 * FUNCTION: sndDevicesInitialSetupPlaybackDevice()
 * Does non-format dependent setup of the playback device.
 */
int PT_DECLSPEC sndDevicesInitialSetupPlaybackDevice(PT_HANDLE *hp_sndDevices, int *ip_status)
{
	struct sndDevicesHdlType *cast_handle;
	WAVEFORMATEX *pwfx;
	HRESULT hr;
    
	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	*ip_status = SND_DEVICES_DEVICE_OPERATION_COMPLETED;

	// Setup playback device if it was opened.
	if( cast_handle->pPlaybackDevice == NULL )
	{
		*ip_status = SND_DEVICES_NULL_PLAYBACK_DEVICE;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_PLAYBACK_DEVICE);
	}

	if (cast_handle->pAudioClientPlayback != NULL)
	{
		SAFE_RELEASE(cast_handle->pAudioClientPlayback);
	}

	// Activate playback device for audio playback.
	hr = cast_handle->pPlaybackDevice->Activate( cast_handle->IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&cast_handle->pAudioClientPlayback);
	ez::trace::line(L"setup.initial device=%ls Activate(IAudioClient) hr=0x%08lx", ez::trace::deviceId(cast_handle->pPlaybackDevice).c_str(), (unsigned long)hr);
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_DEVICE_ACTIVATION_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_ACTIVATION_FAILED);
	}

	if( cast_handle->pAudioClientPlayback == NULL )
	{
		*ip_status = SND_DEVICES_NULL_PLAYBACK_CLIENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_PLAYBACK_CLIENT);
	}

	if( cast_handle->initializationMode == SND_DEVICES_INIT_FOR_PROCESSING )
	{
		// Activate playback device for volume control.
		hr = cast_handle->pPlaybackDevice->Activate(cast_handle->IID_IAudioEndpointVolume, CLSCTX_ALL, NULL, (void**)&cast_handle->pEndptVolPlayback);
		if (FAILED(hr))
		{
			*ip_status = SND_DEVICES_DEVICE_ACTIVATION_FAILED;
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_ACTIVATION_FAILED);
		}
		
		if( cast_handle->pEndptVolPlayback == NULL )
		{
			*ip_status = SND_DEVICES_NULL_VOLUME_ENDPOINT;
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_VOLUME_ENDPOINT);
		}

		const auto playbackId = cast_handle->pwszID[cast_handle->playbackDeviceNum];
		if (!cast_handle->playbackSettingsAreSaved ||
			wcscmp(cast_handle->savedPlaybackDeviceID, playbackId) != 0)
		{
			if (FAILED(sndDevicesRestorePlaybackSettings(cast_handle)))
			{
				*ip_status = SND_DEVICES_SET_MASTER_VOLUME_FAILED;
				return NOT_OKAY;
			}
			float volume = 0.0f;
			BOOL mute = FALSE;
			if (FAILED(cast_handle->pEndptVolPlayback->GetMasterVolumeLevelScalar(&volume)) ||
				FAILED(cast_handle->pEndptVolPlayback->GetMute(&mute)) ||
				FAILED(rememberPlayback(cast_handle, playbackId, volume, mute)))
			{
				*ip_status = SND_DEVICES_GET_MASTER_VOLUME_FAILED;
				return NOT_OKAY;
			}
		}

		// Setup playback device volume control callback
		hr = cast_handle->pEndptVolPlayback->RegisterControlChangeNotify( (IAudioEndpointVolumeCallback*)&(cast_handle->EPVolEventsPlayback) );
		if (FAILED(hr))
		{
			cast_handle->pEndptVolPlayback->Release();
			cast_handle->pEndptVolPlayback = NULL;
			*ip_status = SND_DEVICES_REGISTER_FAILED;
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_REGISTER_FAILED);
		}
	}

	// Get playback device format, this apparently allocates space and modified the pointer to point to that new space.
	pwfx = NULL;
	hr = cast_handle->pAudioClientPlayback->GetMixFormat(&pwfx);
	ez::trace::line(L"setup.initial device=%ls GetMixFormat hr=0x%08lx ch=%d rate=%lu", ez::trace::deviceId(cast_handle->pPlaybackDevice).c_str(), (unsigned long)hr,
		(pwfx != NULL) ? (int)pwfx->nChannels : -1, (pwfx != NULL) ? (unsigned long)pwfx->nSamplesPerSec : 0UL);
	if (FAILED(hr) || pwfx == NULL)
	{
		*ip_status = SND_DEVICES_DEVICE_GET_FORMAT_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_GET_FORMAT_FAILED);
	}

	cast_handle->wfxPlayback = *pwfx;
	CoTaskMemFree(pwfx);

	return(OKAY);
}

/*
 * FUNCTION: sndDevicesFinalSetupPlaybackDevice()
 * Does final format dependent setup of the playback device.
 */
int PT_DECLSPEC sndDevicesFinalSetupPlaybackDevice(PT_HANDLE *hp_sndDevices, int *ip_status)
{
	struct sndDevicesHdlType *cast_handle;
	WAVEFORMATEX *pwfx;
	unsigned int procInfo;
	int numCores;
	DWORD StreamFlags;
	HRESULT hr;
    
	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	*ip_status = SND_DEVICES_DEVICE_OPERATION_COMPLETED;

	if( cast_handle->pPlaybackDevice == NULL )
	{
		*ip_status = SND_DEVICES_NULL_PLAYBACK_DEVICE;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_PLAYBACK_DEVICE);
	}

	// Release and re-activate to get a fresh, uninitialized IAudioClient.
	SAFE_RELEASE(cast_handle->pAudioClientPlayback);
	hr = cast_handle->pPlaybackDevice->Activate(cast_handle->IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&cast_handle->pAudioClientPlayback);
	ez::trace::line(L"setup.final device=%ls Activate(IAudioClient) hr=0x%08lx", ez::trace::deviceId(cast_handle->pPlaybackDevice).c_str(), (unsigned long)hr);
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_DEVICE_ACTIVATION_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_ACTIVATION_FAILED);
	}

	if( cast_handle->pAudioClientPlayback == NULL )
	{
		*ip_status = SND_DEVICES_NULL_PLAYBACK_CLIENT;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_PLAYBACK_CLIENT);
	}

	// Get the current OS
	if( operatingSystemGetSystemProperties(&procInfo, &numCores) != OKAY )
		return(NOT_OKAY);

	// The volume control hide flag can only be used on Win7.
	if( procInfo & OPERATING_SYSTEM_VISTA )
		StreamFlags = 0;
	else
		// The AUDCLNT_SESSIONFLAGS_DISPLAY_HIDE flag hides extra occurences of our volume control in Mixer dialog.
		StreamFlags = AUDCLNT_SESSIONFLAGS_DISPLAY_HIDE;

	// Must call GetMixFormat on the freshly activated client; a copied WAVEFORMATEX is not accepted by Initialize.
	pwfx = NULL;
	hr = cast_handle->pAudioClientPlayback->GetMixFormat(&pwfx);
	ez::trace::line(L"setup.final device=%ls GetMixFormat hr=0x%08lx ch=%d rate=%lu", ez::trace::deviceId(cast_handle->pPlaybackDevice).c_str(), (unsigned long)hr,
		(pwfx != NULL) ? (int)pwfx->nChannels : -1, (pwfx != NULL) ? (unsigned long)pwfx->nSamplesPerSec : 0UL);
	if (FAILED(hr) || pwfx == NULL)
	{
		*ip_status = SND_DEVICES_DEVICE_GET_FORMAT_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_DEVICE_GET_FORMAT_FAILED);
	}

	// Query for the closest supported format before calling Initialize.
	// Some devices (e.g. Bluetooth) return a mix format from GetMixFormat that their driver
	// then rejects in Initialize with AUDCLNT_E_UNSUPPORTED_FORMAT.
	WAVEFORMATEX *pClosestMatch = NULL;

	cast_handle->playbackDeviceIsUnavailable = FALSE;

	const HRESULT hrFormatSupported = cast_handle->pAudioClientPlayback->IsFormatSupported(AUDCLNT_SHAREMODE_SHARED, pwfx, &pClosestMatch);
	ez::trace::line(L"setup.final device=%ls IsFormatSupported hr=0x%08lx closest=%d", ez::trace::deviceId(cast_handle->pPlaybackDevice).c_str(), (unsigned long)hrFormatSupported, (int)(pClosestMatch != NULL));
	// Buffer sizing and DSP conversion were computed before this activation.
	// Refuse a layout change instead of running with stale format metadata.
	const WAVEFORMATEX* accepted = hrFormatSupported == S_OK ? pwfx : nullptr;
	if (accepted != nullptr && ez::audio::sameFrameLayout(cast_handle->wfxPlayback, *accepted))
		hr = ez::audio::initializeSharedEvent(*cast_handle->pAudioClientPlayback, AUDCLNT_SHAREMODE_SHARED,
			StreamFlags | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, accepted);
	else
		hr = AUDCLNT_E_UNSUPPORTED_FORMAT;
	CoTaskMemFree(pwfx);
	CoTaskMemFree(pClosestMatch);
	if (SUCCEEDED(hr)) hr=assignBufferEvent(*cast_handle->pAudioClientPlayback,cast_handle->playbackReady);
	ez::trace::line(L"setup.final device=%ls Initialize hr=0x%08lx", ez::trace::deviceId(cast_handle->pPlaybackDevice).c_str(), (unsigned long)hr);

	if (FAILED(hr))
	{
		if (hr == AUDCLNT_E_DEVICE_IN_USE || hr == AUDCLNT_E_UNSUPPORTED_FORMAT)
			cast_handle->playbackDeviceIsUnavailable = TRUE;
		*ip_status = SND_DEVICES_AUDIO_CLIENT_INIT_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_AUDIO_CLIENT_INIT_FAILED);
	}

	// Get the actual size of the allocated buffer in sample sets, which are called frames.
	hr = cast_handle->pAudioClientPlayback->GetBufferSize(&cast_handle->bufferFrameSizePlayback);
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_GET_BUFFER_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GET_BUFFER_FAILED);
	}

	// Initialize variable for available playback buffer space
	cast_handle->numPlaybackFramesAvailableToFill = cast_handle->bufferFrameSizePlayback;

	// Additional step to setup playback.
	hr = cast_handle->pAudioClientPlayback->GetService( cast_handle->IID_IAudioRenderClient, (void**)&(cast_handle->pAudioClientPlaybackRender));
	if (FAILED(hr))
	{
		*ip_status = SND_DEVICES_GET_SERVICE_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GET_SERVICE_FAILED);
	}

	if( cast_handle->pAudioClientPlaybackRender == NULL )
	{
		*ip_status = SND_DEVICES_PLAYBACK_RENDER_FAILED;
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_PLAYBACK_RENDER_FAILED);
	}

	// Calculate the actual duration of the allocated capture buffer, in REF TIME tics.
	cast_handle->hnsActualDurationPlayback = (REFERENCE_TIME)((double)SND_DEVICES_REFTIMES_PER_SEC * (double)cast_handle->bufferFrameSizePlayback / (double)cast_handle->wfxPlayback.nSamplesPerSec);

	return(OKAY);
}

// Historical public entry point for restoring only engine-owned settings.
int PT_DECLSPEC sndDevicesRestoreDefaultDevice(PT_HANDLE* hp_sndDevices, int* resultFlag)
{
	auto* handle = reinterpret_cast<sndDevicesHdlType*>(hp_sndDevices);
	if (handle == nullptr || resultFlag == nullptr)
		return NOT_OKAY;

	handle->ignoreVolumeCallbacks = true;
	sndDevices_ReleaseAllAudioObjects(hp_sndDevices);
	SAFE_RELEASE(handle->pAudioCaptureLoopback);
	SAFE_RELEASE(handle->pAudioClientCapture);
	SAFE_RELEASE(handle->pAudioClientPlaybackRender);
	SAFE_RELEASE(handle->pAudioClientPlayback);
	const auto playback = sndDevicesRestorePlaybackSettings(handle);
	const auto format = sndDevicesRestoreCaptureFormat(handle);
	*resultFlag = FAILED(playback) ? SND_DEVICES_SET_MASTER_VOLUME_FAILED :
		FAILED(format) ? SND_DEVICES_DEVICE_SET_FORMAT_FAILED : SND_DEVICES_DEVICE_OPERATION_COMPLETED;
	return *resultFlag == SND_DEVICES_DEVICE_OPERATION_COMPLETED ? OKAY : NOT_OKAY;
}
