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

#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <stdio.h>
#include <math.h>

#include <mmreg.h>
#include <initguid.h>
#include <Mmdeviceapi.h>
#include <Audioclient.h>
#include <Functiondiscoverykeys_devpkey.h>
#include <endpointvolume.h>

#include "slout.h"
#include "mry.h"
#include "u_sndDevices.h"
#include "sndDevices.h"
#include "ezDeviceEnumeration.h"
#include <memory>
#include <wrl/client.h>


namespace {
struct PropertyValue
{
	PROPVARIANT value{};
	~PropertyValue() { PropVariantClear(&value); }
};
using EndpointId = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>;


}

//extern CsndDevicesMMNotificationClient g_DeviceEvents;	// This is for registering the device callbacks.

// Gets an array of objects for all audio devices and stores indexes to the default device and DFX device if installed.
int PT_DECLSPEC sndDevices_GetAll(PT_HANDLE* hp_sndDevices, int* ip_num_devices)
{
	HRESULT hr;
	IMMDevicePtr pDefaultDevice = NULL;
	IMMDeviceEnumeratorPtr pEnumerator = NULL;
	IMMDeviceCollectionPtr pCollectionAllDevices;
	UINT  deviceCount;
	IPropertyStorePtr pProps = NULL;
	LPWSTR defaultIdRaw = nullptr;
	ULONG i;
	int k;


	struct sndDevicesHdlType* cast_handle;

	cast_handle = (struct sndDevicesHdlType*)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	// Release any IMMDevice handles left over from a previous enumeration before they are
	// overwritten below. sndDevices_GetAll can be called repeatedly (the reinit loop calls
	// it up to 20 times per sndDevicesReInit, and the GUI calls it on device changes), so
	// every stale handle would otherwise be leaked. pCaptureDevice/pPlaybackDevice alias
	// pAllDevices[] entries (no separate reference) and are only used during setup on the
	// GUI thread - never by the audio processing thread - so NULL them here too.
	for (i = 0; i < SND_DEVICES_MAX_NUM_DEVICES; i++)
	{
		if (cast_handle->pAllDevices[i] != NULL)
		{
			cast_handle->pAllDevices[i]->Release();
			cast_handle->pAllDevices[i] = NULL;
		}
	}
	cast_handle->pCaptureDevice = NULL;
	cast_handle->pPlaybackDevice = NULL;

	// Copy current devices to previous devices to allow new device detection
	if ((cast_handle->numRealDevices > 0) && (cast_handle->numRealDevices != cast_handle->numPreviousRealDevices))
	{
		for (k = 0; k < cast_handle->numRealDevices; k++)
		{
			if (cast_handle->pwszIDRealDevices[k] != NULL)
			{
				wcscpy(cast_handle->pwszIDPreviousRealDevices[k], cast_handle->pwszIDRealDevices[k]);
			}
		}

		cast_handle->numPreviousRealDevices = cast_handle->numRealDevices;
	}
	cast_handle->numRealDevices = 0;
	cast_handle->totalNumDevices = 0;
	cast_handle->dfxDeviceNum = SND_DEVICES_DEVICE_NOT_PRESENT;
	cast_handle->defaultDeviceNum = SND_DEVICES_DEVICE_NOT_PRESENT;
	*ip_num_devices = 0;

	hr = CoCreateInstance(cast_handle->CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, cast_handle->IID_IMMDeviceEnumerator, (void**)&pEnumerator);
	if (FAILED(hr)) SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_INSTANCE_CREATE_FAILED)

		// Enumerate all playback audio devices, "eRender" means look only for playback devices.
		hr = pEnumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &pCollectionAllDevices);
	if (FAILED(hr)) SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_ENUMERATE_FAILED)

		// Now get total number of playback devices
		hr = pCollectionAllDevices->GetCount(&deviceCount);
	if (FAILED(hr)) SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GETCOUNT_FAILED)

	if (!ez::enumeration::fitsDeviceTable(deviceCount, cast_handle->pAllDevices))
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GETCOUNT_FAILED);



	// There are no active sound devices and thus also no default device.
	if (deviceCount == 0)
	{
		cast_handle->numRealDevices = 0;
		cast_handle->dfxDeviceNum = SND_DEVICES_DEVICE_NOT_PRESENT;
		cast_handle->defaultDeviceNum = SND_DEVICES_DEVICE_NOT_PRESENT;
		return(OKAY);
	}

	// First get the ID string for the current default playback device.
	hr = pEnumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &pDefaultDevice);
	if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GET_AUDIOENDPOINT_FAILED);

	if (pDefaultDevice != nullptr)
		hr = pDefaultDevice->GetId(&defaultIdRaw);
	EndpointId defaultId(defaultIdRaw, CoTaskMemFree);
	if (pDefaultDevice != nullptr && (FAILED(hr) || !defaultId))
		SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GETID_FAILED);

	// -------------------------------------------------------------------------
	// Pass 1: Retrieve all device handles, IDs, names, and identify the DFX
	//         device index before classifying any device as "real".
	// -------------------------------------------------------------------------
	int dfxIndex = SND_DEVICES_DEVICE_NOT_PRESENT;
	int defaultIndex = SND_DEVICES_DEVICE_NOT_PRESENT;

	for (i = 0; i < deviceCount; i++)
	{
		hr = pCollectionAllDevices->Item(i, &(cast_handle->pAllDevices[i]));
		if (FAILED(hr))
		{
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GET_INDEXED_DEVICE_FAILED);
		}

		// Get and store the endpoint ID string for this device.
		LPWSTR pID = NULL;
		cast_handle->pwszID[i][0] = L'\0';
		cast_handle->deviceFriendlyName[i][0] = L'\0';
		cast_handle->deviceDescription[i][0] = L'\0';
		cast_handle->deviceFormFactor[i][0] = L'\0';
		cast_handle->deviceNumChannel[i] = 0;
		cast_handle->deviceState[i] = 0;
		cast_handle->deviceIsSafeRender[i] = false;
		hr = cast_handle->pAllDevices[i]->GetId(&pID);
		EndpointId itemId(pID, CoTaskMemFree);
		if (FAILED(hr) || !itemId)
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_GETID_FAILED);

		// Access the registry properties for this device.
		hr = cast_handle->pAllDevices[i]->OpenPropertyStore(STGM_READ, &pProps);
		if (FAILED(hr))
		{
			SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_INSTANCE_CREATE_FAILED);
		}

		PropertyValue friendlyName, description;
		if (FAILED(pProps->GetValue(PKEY_Device_FriendlyName, &friendlyName.value)) ||
			FAILED(pProps->GetValue(PKEY_Device_DeviceDesc, &description.value)) ||
			friendlyName.value.vt != VT_LPWSTR || description.value.vt != VT_LPWSTR ||
			!ez::enumeration::copyString(cast_handle->deviceFriendlyName[i], friendlyName.value.pwszVal) ||
			!ez::enumeration::copyString(cast_handle->deviceDescription[i], description.value.pwszVal) ||
			!ez::enumeration::copyString(cast_handle->pwszID[i], itemId.get()))
			continue;
		{

			// Read the endpoint form factor and map it to a type string.
			PROPVARIANT FormFactor;
			PropVariantInit(&FormFactor);
			if (SUCCEEDED(pProps->GetValue(PKEY_AudioEndpoint_FormFactor, &FormFactor)) && FormFactor.vt == VT_UI4)
			{
				const wchar_t* formFactorStr = L"Unknown";
				switch (FormFactor.uintVal)
				{
				case RemoteNetworkDevice:       formFactorStr = L"NetworkDevice"; break;
				case Speakers:                  formFactorStr = L"Speakers"; break;
				case LineLevel:                 formFactorStr = L"LineLevel"; break;
				case Headphones:                formFactorStr = L"Headphones"; break;
				case Microphone:                formFactorStr = L"Microphone"; break;
				case Headset:                   formFactorStr = L"Headset"; break;
				case Handset:                   formFactorStr = L"Handset"; break;
				case UnknownDigitalPassthrough: formFactorStr = L"DigitalPassthrough"; break;
				case SPDIF:                     formFactorStr = L"SPDIF"; break;
				case DigitalAudioDisplayDevice: formFactorStr = L"HDMI"; break;
				default:                        formFactorStr = L"Unknown"; break;
				}
				wcscpy(cast_handle->deviceFormFactor[i], formFactorStr);
			}
			else
			{
				wcscpy(cast_handle->deviceFormFactor[i], L"Unknown");
			}
			PropVariantClear(&FormFactor);

			Microsoft::WRL::ComPtr<IAudioClient> client;
			WAVEFORMATEX* rawFormat = nullptr;
			if (SUCCEEDED(cast_handle->pAllDevices[i]->Activate(cast_handle->IID_IAudioClient,
				CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()))) && client)
				hr = client->GetMixFormat(&rawFormat);
			std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(rawFormat, CoTaskMemFree);
			if (SUCCEEDED(hr) && format)
				cast_handle->deviceNumChannel[i] = format->nChannels;

			// Check ID strings to see if this is the default device.
			if (defaultId.get() != NULL && wcscmp(cast_handle->pwszID[i], defaultId.get()) == 0)
				defaultIndex = i;

			const auto driver = ez::endpoint::driverForWindowsEndpoint(cast_handle->pwszID[i]);
			if (driver == ez::endpoint::Driver::fxSound)
				dfxIndex = i;
			cast_handle->deviceIsSafeRender[i] = driver == ez::endpoint::Driver::other;

			hr = cast_handle->pAllDevices[i]->GetState(&cast_handle->deviceState[i]);
			if (FAILED(hr))
			{
				return(NOT_OKAY);
			}
		}

	}

	// -------------------------------------------------------------------------
	// Pass 2: Now that dfxDeviceNum is fully resolved, classify all non-DFX
	//         devices as real playback devices.
	// -------------------------------------------------------------------------
	for (i = 0; i < deviceCount; i++)
	{
		// EZ Sound: a BEACN Mix Create channel is a mixer input, not an output.
		// Sound sent to it returns to the engine input (see ezEndpointPolicy.h).
		if (cast_handle->deviceIsSafeRender[i] && (int)i != dfxIndex &&
			(dfxIndex == SND_DEVICES_DEVICE_NOT_PRESENT ||
			 wcscmp(cast_handle->pwszID[i], cast_handle->pwszID[dfxIndex]) != 0))
		{
			cast_handle->pwszIDRealDevices[cast_handle->numRealDevices] = cast_handle->pwszID[i];
			cast_handle->deviceFriendlyNameRealDevices[cast_handle->numRealDevices] = cast_handle->deviceFriendlyName[i];
			cast_handle->deviceDescriptionRealDevices[cast_handle->numRealDevices] = cast_handle->deviceDescription[i];
			cast_handle->numRealDevices += 1;
		}
	}


	cast_handle->dfxDeviceNum = dfxIndex;
	cast_handle->defaultDeviceNum = defaultIndex;
	cast_handle->totalNumDevices = deviceCount;
	*ip_num_devices = deviceCount;
	return(OKAY);
}
