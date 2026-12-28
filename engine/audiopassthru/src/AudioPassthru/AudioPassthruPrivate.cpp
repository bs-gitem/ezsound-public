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

//#include "stdafx.h"
#include "u_AudioPassthru.h"
#include "sndDevices.h"
#include "reg.h"
#include "ezEndpointPolicy.h"
#include "ezRouteTrace.h"
#include "ezWorkerStop.h"
#include "ezAudioOperations.h"
#include <utility>
#include <exception>
#include <Avrt.h>
#include <xmmintrin.h>

#pragma comment(lib, "avrt.lib")

#define DFXG_SND_SERVER_KILL_THREAD_TIMEOUT_MSECS		  3000
#define DFXG_TRUNCATED_DRIVER_TEXT_LENGTH			      50

// See https://stackoverflow.com/questions/6472948/converting-member-function-pointer-to-timerproc
//std::map<UINT_PTR, AudioPassthru*> AudioPassthru::m_AudioPassthruClassMap;  //definition

// According to Paul's note, sndDevice handle must be declared statically.
// He didn't explain fully why (something to do with device event callbacks) 
// but without doing this I was getting access violiation excpeiotn in MMDevApi.dll so 
// there is some truth to it.
// COM notifications and an abandoned worker may outlive application objects.
sndDevicesHdlType& AudioPassthruPrivate::s_sndDevices_ = *new sndDevicesHdlType{};
bool AudioPassthruPrivate::s_workerAbandoned_ = false;
std::mutex AudioPassthruPrivate::s_callbackMutex_;
AudioPassthruCallback* AudioPassthruPrivate::s_callback_ = nullptr;

AudioPassthruPrivate::AudioPassthruPrivate()
{
	hp_sndDevices_ = nullptr;
	hProcessingThread_ = NULL;
	ProcessingThreadID_ = (DWORD)0;
	swprintf(wcp_playback_device_guid_, PT_MAX_GENERIC_STRLEN, L"");
	b_no_valid_snd_device_dialog_shown_ = false;
	debug_ = IS_TRUE;
}

AudioPassthruPrivate::~AudioPassthruPrivate()
{
	int i_result_flag;

	if (hp_sndDevices_ == NULL)
		return;

	// The restore, the stream release, the unregistration and the CoUninitialize all belong on the thread
	// that started the engine. Off that thread nothing is touched, so no COM count is left half balanced.
	if (!ez::audio::comOwnerMatches(s_sndDevices_.comOwnerThreadId, GetCurrentThreadId()))
	{
		ez::trace::line(L"engine teardown skipped: not the owner thread (owner=%lu current=%lu)",
			(unsigned long)s_sndDevices_.comOwnerThreadId, (unsigned long)GetCurrentThreadId());
		return;
	}

	const auto restored = sndDevicesRestoreDefaultDevice(hp_sndDevices_, &i_result_flag);
	ez::trace::line(L"route shutdown restore=%d status=%d", restored, i_result_flag);
	// Leave a failed journal on disk and allow the next launch to retry it.
	if (s_sndDevices_.captureFormatLock)
		CloseHandle(std::exchange(s_sndDevices_.captureFormatLock, nullptr));
	sndDevicesFree(hp_sndDevices_);

	hp_sndDevices_ = NULL;
}

bool AudioPassthruPrivate::shutdownWorker()
{
	int timedOut = IS_FALSE;
	const int result = killProcessingThread(&timedOut);
	if (result == OKAY && !timedOut)
		return true;

	// The thread still owns access to this object, its device state and its DSP.
	// Keep them alive and reject another engine launch until the app restarts.
	s_workerAbandoned_ = true;
	if (timedOut)
		OutputDebugStringW(L"EZ Sound: audio worker shutdown timed out; state retained.\n");
	else
		OutputDebugStringW(L"EZ Sound: audio worker wait failed; state retained.\n");
	ez::trace::line(L"audio worker shutdown wait result=%d timeout=%d; state retained", result, timedOut);
	return false;
}

int AudioPassthruPrivate::init()
{
	if (s_workerAbandoned_ || FAILED(sndDevicesRecoverCaptureFormat()))
		return NOT_OKAY;

	hp_sndDevices_ = reinterpret_cast<PT_HANDLE*>(&s_sndDevices_);
	int status_flag;
	
	/* Initialize the handle */
	if (sndDevicesInit(this->hp_sndDevices_, NULL, SND_DEVICES_INIT_FOR_PROCESSING, debug_, &status_flag) != OKAY)
		return(NOT_OKAY);

	s_sndDevices_.deviceChangeCallback = onDeviceChange;

	if (status_flag != SND_DEVICES_DEVICE_OPERATION_COMPLETED)
	{
		// Its possible that the audio system was in transition and returned a not ready status that caused us to arrive here.
		// The timer will force a call to sndDevicesReInit on first play attempt so there is no need to call it here, this section should only deal with fatal errors.
		if (debug_)
		{
			//swprintf(cast_handle->wcp_msg1, 2048, L"dfxg_SndServerInit(): sndDevicesInit failed, status_flag = %d", status_flag);
			//(cast_handle->slout1)->Message_Wide(FIRST_LINE, cast_handle->wcp_msg1);
		}

		// Fatal errors.
		if (status_flag == SND_DEVICES_MP3_DLL_LOAD_FAILED)
		{
			// We were unable to load the MP3 decoding dll (only applies to MR), in addition to putting trace statement here we may want to add message box to user here.
		}
	}

	/* Initialize code for fixing the case of HDMI monitors being plugged in */
	//if (dfxg_SndServerHdmiFixInit(hp_dfxg) != OKAY)
		//return(NOT_OKAY);

	//pDspProcessingModule_->init();

	return(OKAY);
}

void AudioPassthruPrivate::setDspProcessingModule(std::shared_ptr<DfxDsp> dsp)
{
	p_dfx_dsp_ = std::move(dsp);
	if (hProcessingThread_ != NULL && hProcessingThread_ != INVALID_HANDLE_VALUE &&
		workerDsp_ != p_dfx_dsp_)
	{
		stopRequested_.store(true);
		s_sndDevices_.stopAudioCaptureAndPlaybackLoop.store(1);
	}
}


std::vector<SoundDevice> AudioPassthruPrivate::getSoundDevices(bool active_devices)
{
	if (checkDeviceChanges())
	{
		int timedOut = IS_FALSE;
		if (killProcessingThread(&timedOut) == OKAY && !timedOut)
			sndDevices_GetAll(hp_sndDevices_, &(s_sndDevices_.totalNumDevices));
	}

	sndDeviceHandleToSoundDevices(active_devices);
	return sound_devices_;
}

int AudioPassthruPrivate::sndDeviceHandleToSoundDevices(bool active_devices)
{
	int i_resultFlag;
	wchar_t wcp_user_seleted_playback_device_guid[PT_MAX_GENERIC_STRLEN]{};
	wchar_t wcp_targeted_real_playback_device_guid[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_capture_device_guid[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_dfx_device_guid[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_default_device_guid[PT_MAX_GENERIC_STRLEN];

	// Cast the handle so we can access its data.
	struct sndDevicesHdlType *cast_handle;
	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices_;

	// Clear SoundDevices
	sound_devices_.clear();

	// EZ Sound: the stored output choice (upstream left this buffer without a value).
	if (sndDeviceReadFromRegistry(hp_sndDevices_, REG_CURRENT_USER, SND_DEVICES_REGISTRY_USER_SELECTED_PLAYBACK_WIDE, wcp_user_seleted_playback_device_guid) != OKAY)
		wcp_user_seleted_playback_device_guid[0] = L'\0';

	// Get the guid of the currently selected real playback device
	if (sndDevicesGetID(hp_sndDevices_, SND_DEVICES_TARGETED_REAL_PLAYBACK, wcp_targeted_real_playback_device_guid, &i_resultFlag) != OKAY ||
		sndDevicesGetID(hp_sndDevices_, SND_DEVICES_CAPTURE, wcp_capture_device_guid, &i_resultFlag) != OKAY ||
		sndDevicesGetID(hp_sndDevices_, SND_DEVICES_VIRTUAL_PLAYBACK_DFX, wcp_dfx_device_guid, &i_resultFlag) != OKAY ||
		sndDevicesGetID(hp_sndDevices_, SND_DEVICES_DEFAULT, wcp_default_device_guid, &i_resultFlag) != OKAY)
	{
		return(NOT_OKAY);
	}

	for (int index = 0; index < cast_handle->totalNumDevices; index++) 
	{
		if (cast_handle->pwszID[index][0] == L'\0' || cast_handle->deviceFriendlyName[index] == NULL)
		{
			continue;
		}

		if (active_devices && cast_handle->deviceState[index] != DEVICE_STATE_ACTIVE)
		{
			continue;
		}

		SoundDevice sound_device;
		sound_device.pwszID = std::wstring(cast_handle->pwszID[index]);
		sound_device.deviceFriendlyName = std::wstring(cast_handle->deviceFriendlyName[index]);
		sound_device.deviceDescription = std::wstring(cast_handle->deviceDescription[index] != NULL ? cast_handle->deviceDescription[index] : L"");
		sound_device.deviceNumChannel = cast_handle->deviceNumChannel[index];
		sound_device.deviceFormFactor = std::wstring(cast_handle->deviceFormFactor[index]);
		if (cast_handle->deviceState[index] == DEVICE_STATE_ACTIVE)
		{
			sound_device.isActive = true;
		}
		else
		{
			sound_device.isActive = false;
        }

		// Skip mono devices if SND_DEVICES_MONO_BUG_SKIP_MONO_DEVICES is IS_TRUE
		if (SND_DEVICES_MONO_BUG_SKIP_MONO_DEVICES && sound_device.deviceNumChannel == 1)
		{
			continue;
		}

		// Figure out if this is a real device or not
		sound_device.isRealDevice = false;
		for (int index2 = 0; index2 < cast_handle->numRealDevices; index2++) 
		{
			if (sound_device.pwszID == cast_handle->pwszIDRealDevices[index2]) 
			{
				sound_device.isRealDevice = true;
			}
		}

		if (sound_device.pwszID == wcp_user_seleted_playback_device_guid)
		{
			sound_device.isUserSelectedPlaybackDevice = true;
		}
		if (sound_device.pwszID == wcp_targeted_real_playback_device_guid &&
			sound_device.pwszID != wcp_dfx_device_guid)
		{
			sound_device.isTargetedRealPlaybackDevice = true;
		}
		if (sound_device.pwszID == wcp_capture_device_guid)
		{
			sound_device.isCaptureDevice = true;
		}
		if (sound_device.pwszID == wcp_dfx_device_guid)
		{
			sound_device.isDFXDevice = true;
		}
		if (sound_device.pwszID == wcp_default_device_guid)
		{
			sound_device.isDefaultDevice = true;
		}

		sound_devices_.push_back(sound_device);
	}	

	return(OKAY);
}

void AudioPassthruPrivate::onDeviceChange()
{
	// This runs on an OS callback thread. Post the change only. The owner thread in processTimer()
	// decides about retrying, so no plain flag is shared between the two threads.
	s_sndDevices_.deviceChangeGate.notify();

	const std::lock_guard<std::mutex> lock(s_callbackMutex_);
	if (s_callback_ != nullptr)
	{
		s_callback_->onSoundDeviceChange(false);
	}
}

/*
* FUNCTION: killProcessingThread()
* DESCRIPTION:
*
*  If the processing thread is running, kill it.
*  This function does not return until the thread has been killed or it times out
*  trying to kill the thread.
*
*/
int AudioPassthruPrivate::killProcessingThread(int *ip_timed_out)
{
	return stopWorker(ip_timed_out);
}

int AudioPassthruPrivate::stopWorker(int* timedOut)
{
	*timedOut = IS_FALSE;
	reportAt_ = 0; // A stopped engine reports nothing.
	if (hProcessingThread_ == INVALID_HANDLE_VALUE)
		hProcessingThread_ = NULL;
	if (hProcessingThread_ == NULL)
		return OKAY;

	stopRequested_.store(true);
	s_sndDevices_.stopAudioCaptureAndPlaybackLoop.store(1);
	using ez::worker::WaitResult;
	const auto result = ez::worker::stop(
		[&] {
			const DWORD status = WaitForSingleObject(hProcessingThread_, DFXG_SND_SERVER_KILL_THREAD_TIMEOUT_MSECS);
			if (status == WAIT_OBJECT_0)
				return WaitResult::finished;
			return status == WAIT_TIMEOUT ? WaitResult::pending : WaitResult::failed;
		},
		[&] {
			CloseHandle(hProcessingThread_);
			hProcessingThread_ = NULL;
		});
	*timedOut = result == WaitResult::pending;
	return result == WaitResult::failed ? NOT_OKAY : OKAY;
}

/*
* FUNCTION: setBufferLength()
* DESCRIPTION:
*
*  Sets the buffer length.
*
*/
int AudioPassthruPrivate::setBufferLength(int i_buffer_length_msecs)
{
	int i_timed_out;

	/*
	* Set the new buffer setting.
	* This just sets registry value which will be picked up during reinit.
	*/
	if (sndDevicesSetBufferSizeMilliSecs(hp_sndDevices_, i_buffer_length_msecs) != OKAY)
		return(NOT_OKAY);

	/* Kill the processing thread, so that the timer will then restart it with the new buffer setting */
	if (killProcessingThread(&i_timed_out) != OKAY)
		return(NOT_OKAY);

	/* If the killing of processing attempt timed out, then we can't do anything else */
	if (i_timed_out)
		return(OKAY);

	return(OKAY);
}

bool AudioPassthruPrivate::prepareWorker()
{
	auto& devices = s_sndDevices_;
	if (devices.wfxCapture.nChannels == 0 || devices.wfxPlayback.nChannels == 0 ||
		devices.upsampleRatio < 1 || devices.upsampleRatio > 16 ||
		devices.captureBufAllocSize <= 0 || devices.playbackBufAllocSize <= 0 ||
		!devices.fCaptureBuf || !devices.fPlaybackBuf)
		return false;

	const auto frames = ez::audio::frameCapacity(devices);
	if (frames == 0)
		return false;

	try
	{
		devices.captureFifo.configure(devices.wfxCapture.nChannels,
			ez::audio::fifoCapacity(devices.wfxCapture.nSamplesPerSec, frames));
		workerDsp_ = p_dfx_dsp_;
		workerFormat_ = devices.wfxDfxProcessing;
		const auto& format = workerFormat_;
		workerDspReady_ = workerDsp_ && format.wBitsPerSample == 32 &&
			(format.nChannels != 1 || !SND_DEVICES_MONO_BUG_DO_NOT_PROCESS) &&
			workerDsp_->setSignalFormat(format.wBitsPerSample, format.nChannels,
				format.nSamplesPerSec, format.wBitsPerSample) == OKAY;
	}
	catch (const std::exception&)
	{
		return false;
	}
	return true;
}

/*
* FUNCTION: processTimer()
* DESCRIPTION:
*
*  Process the snd server timer.
*/
int AudioPassthruPrivate::processTimer()
{
	BOOL b_need_to_start_thread;
	DWORD d_ExitCode;
	int numRealDevices;
	int DfxDeviceEnabledFlag;
	int statusFlag;
	const wchar_t* restartReason = L"";
	b_need_to_start_thread = FALSE;

	/*
	* Check if we need to start the thread for the first time or restart it.
	* Keep in mind that the main thread will kill itself if anything changes in terms of active soundcards.
	* This is kind of a brute force way of reinitializing and taking care of changes.
	*/
	if (hProcessingThread_ == NULL)
	{
		b_need_to_start_thread = TRUE;
		restartReason = L"no processing thread";
	}
	else if (hProcessingThread_ == INVALID_HANDLE_VALUE)
	{
		// Playback device was unavailable on the last attempt. Wait for a device change (a newer
		// generation than the one the last attempt started from) before retrying, to avoid hammering sndDevicesReInit.
		if (s_sndDevices_.deviceChangeGate.retryAllowed() || !s_sndDevices_.playbackDeviceIsUnavailable)
		{
			s_sndDevices_.playbackDeviceIsUnavailable = FALSE;
			hProcessingThread_ = NULL;  // allow retry on next tick
			ez::trace::line(L"processTimer retry allowed: device change seen");
		}
		else if (reportAt_ != 0 && GetTickCount64() >= reportAt_)
		{
			// No notice, so no retry comes. The Public equalizer ends and Windows gets its old output back.
			reportAt_ = 0;
			if (s_callback_ != nullptr)
				s_callback_->onSoundDeviceChange(true);
		}
	}
	else
	{
		const DWORD wait = WaitForSingleObject(hProcessingThread_, 0);
		if (wait == WAIT_FAILED)
			return NOT_OKAY;
		if (wait == WAIT_OBJECT_0)
		{
			d_ExitCode = 0;
			GetExitCodeThread(hProcessingThread_, &d_ExitCode);
			b_need_to_start_thread = TRUE;
			restartReason = L"processing thread exited";
			ez::trace::line(L"processTimer thread exited code=%lu", (unsigned long)d_ExitCode);
			CloseHandle(hProcessingThread_);
			hProcessingThread_ = NULL;
			if (d_ExitCode != OKAY)
			{
				int status = 0;
				sndDevicesRestoreDefaultDevice(hp_sndDevices_, &status);
				s_sndDevices_.playbackDeviceIsUnavailable = TRUE;
				s_sndDevices_.deviceChangeGate.pauseAfterAttempt();
				hProcessingThread_ = INVALID_HANDLE_VALUE;
				// Exclusive use of a device sends no device notice, and the notice for an unplug can come a
				// moment after the stream dies. Give it one second before the owner hears of the failure.
				reportAt_ = GetTickCount64() + 1000;
				return NOT_OKAY;
			}
		}
	}

	if (b_need_to_start_thread)
	{
		/* Initialize flag which can be set by the outside telling thread to end */
		stopRequested_.store(false);

		// Mark the start of this attempt. A notice that arrives from here on, while the worker runs or
		// after it fails, still allows the next retry. The failure path above keeps this mark.
		s_sndDevices_.deviceChangeGate.beginAttempt();
		reportAt_ = 0;

		/* Reinit the sndDevices module */
		const auto reinit = sndDevicesReInit(hp_sndDevices_, SND_DEVICES_INIT_FOR_PROCESSING,
			&numRealDevices, &DfxDeviceEnabledFlag, &statusFlag);

		if (reinit == OKAY && statusFlag == SND_DEVICES_DEVICE_OPERATION_COMPLETED &&
			numRealDevices > 0 && DfxDeviceEnabledFlag == IS_TRUE && prepareWorker())
		{
			ez::trace::line(L"processTimer restart (%ls): reinit=%d status=%d numReal=%d dfxEnabled=%d -> start thread", restartReason, (int)reinit, statusFlag, numRealDevices, DfxDeviceEnabledFlag);
			b_no_valid_snd_device_dialog_shown_ = false;
			hProcessingThread_ = CreateThread(NULL, 0, processingThread, (LPVOID)this, 0L, &ProcessingThreadID_);
			if (hProcessingThread_ == NULL)
			{
				int status = 0;
				sndDevicesRestoreDefaultDevice(hp_sndDevices_, &status);
				return NOT_OKAY;
			}
		}
		else
		{
			// No usable playback path right now:
			//  - No real (physical) playback device is present (numRealDevices == 0), or
			//  - The DFX virtual device is not enabled/found, or
			//  - The playback device is unavailable (e.g. AUDCLNT_E_UNSUPPORTED_FORMAT /
			//    AUDCLNT_E_DEVICE_IN_USE, signaled by playbackDeviceIsUnavailable).
			// In every case there is nothing to be gained from re-running sndDevicesReInit
			// every 100ms, which would both burn CPU and leak COM objects on every retry
			// (each reinit re-enumerates all devices and re-activates the audio clients).
			// Use INVALID_HANDLE_VALUE as a sentinel to pause retries. onDeviceChange() posts a
			// notice to the generation counter. processTimer() allows a retry once the counter
			// differs from the value at the start of the failed attempt.
			ez::trace::line(L"processTimer restart (%ls): reinit=%d status=%d numReal=%d dfxEnabled=%d -> NO thread, retry paused", restartReason, (int)reinit, statusFlag, numRealDevices, DfxDeviceEnabledFlag);
			s_sndDevices_.playbackDeviceIsUnavailable = TRUE;
			s_sndDevices_.deviceChangeGate.pauseAfterAttempt();
			hProcessingThread_ = INVALID_HANDLE_VALUE;
		}

		if (s_callback_ != nullptr)
			s_callback_->onSoundDeviceChange(true);

		/* Check if a new playback device has been selected */
		/*
		if (dfxg_SndServerHdmiFixCheckForNewPlaybackDevice(hp_dfxg) != OKAY)
			return(NOT_OKAY);
		*/
	}

	return(OKAY);
}

/*
* FUNCTION: threadWorker()
* DESCRIPTION:
*/
DWORD AudioPassthruPrivate::threadWorker(void)
{
	float *fp_buffer;
	int numSampleSets;
	WAVEFORMATEX *pwfx;
	bool formatChanged = false;
	int resultFlag;
	DWORD outcome = OKAY;
	DWORD mmTask = 0;
	struct Scheduling {
		HANDLE task;
		unsigned int previousMxcsr;
		~Scheduling() {
			_mm_setcsr(previousMxcsr);
			if (task) AvRevertMmThreadCharacteristics(task);
		}
	} scheduling{AvSetMmThreadCharacteristicsW(L"Pro Audio",&mmTask),_mm_getcsr()};
	_mm_setcsr(scheduling.previousMxcsr | 0x8040); // Flush and ignore denormals on this thread.
	s_sndDevices_.packetStats = {};
	s_sndDevices_.captureFifo.clear();

	// Start capture.
	if (sndDevicesStartStopCapture(hp_sndDevices_, SND_DEVICES_START_CAPTURE) != OKAY)
		return(NOT_OKAY);

	/*
	* Keep looping until a goto statement is reached to kill the thread
	* Also, constantly check to see the kill_thread flag has been set from the outside.
	*/
	while (1)
	{
		/* Check if thread has been signaled to end */
		if (stopRequested_.load())
			goto KillProcessingThread;

		// Does the data capture and returns a pointer to the data and signal info to be used for in place audio processing.
		// NOT_OKAY is only returned for catastrophic errors but if resultFlag != SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS
		// then typically a change in a device property has caused the capture or playback operation to fail, in this
		// case we need to exit this thread so a reinitialization can be done.
		if (sndDevicesDoCapture(hp_sndDevices_, &fp_buffer, &numSampleSets, &pwfx, &resultFlag) != OKAY)
		{
			outcome = NOT_OKAY;
			goto KillProcessingThread;
		}

		// A non-successful flag will typically be due to a change in the playback devices properties.
		if (resultFlag != SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS)
			goto KillProcessingThread;

		/* Check if thread has been signaled to end */
		if (stopRequested_.load())
			goto KillProcessingThread;

		if (numSampleSets > 0)
		{
			formatChanged = !pwfx || !ez::audio::sameFrameLayout(workerFormat_, *pwfx);
			if (workerDspReady_ && !formatChanged)
				workerDsp_->processAudio(reinterpret_cast<short*>(fp_buffer),
					reinterpret_cast<short*>(fp_buffer), numSampleSets, IS_FALSE);

			/* Check if thread has been signaled to end */
			if (stopRequested_.load())
				goto KillProcessingThread;

			/* A non-successful flag will typically be due to a change in the playback devices properties. */
			if (resultFlag != SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS)
				goto KillProcessingThread;
		}

		/*
		* Plays processed buffer.
		* NOTE: This needs to outside of the if block so that unplayed buffers can still be played.
		*       It is okay to call this even when all buffers have already been played.
		*/
		if (!mute_.load())
		{
			if (sndDevicesDoPlayback(hp_sndDevices_, &resultFlag) != OKAY)
			{
				outcome = NOT_OKAY;
				goto KillProcessingThread;
			}
		}
		

		/* Make sure the playback succeeded */
		if (resultFlag != SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS)
			goto KillProcessingThread;
		// Let this packet play dry, then let the control timer prepare the new stream.
		if (formatChanged)
			goto KillProcessingThread;
	}

KillProcessingThread:

	// Stop capture.
	if (sndDevicesStartStopCapture(hp_sndDevices_, SND_DEVICES_STOP_CAPTURE) != OKAY)
		return(NOT_OKAY);

	return outcome;
}

/*
* FUNCTION: processingThread()
* DESCRIPTION:
*/
DWORD WINAPI AudioPassthruPrivate::processingThread(LPVOID lpParam)
{
	auto* owner = static_cast<AudioPassthruPrivate*>(lpParam);
	return ez::audio::runWithCom(
		[] { return CoInitialize(nullptr); },
		[] { CoUninitialize(); },
		[&] { return owner->threadWorker(); });
}

void AudioPassthruPrivate::mute(bool mute)
{
	mute_.store(mute);
}

void AudioPassthruPrivate::registerCallback(AudioPassthruCallback* callback)
{
	const std::lock_guard<std::mutex> lock(s_callbackMutex_);
	s_callback_ = callback;
}

bool AudioPassthruPrivate::isPlaybackDeviceAvailable()
{
    BOOL availability;

    sndDevicesGetPlaybackDeviceAvialblility(hp_sndDevices_, &availability);
    if (availability == TRUE)
        return true;
    else
        return false;
}

bool AudioPassthruPrivate::checkDeviceChanges()
{
    BOOL deviceChanged;

	sndCheckDeviceChanges(hp_sndDevices_, &deviceChanged);
	if (deviceChanged == TRUE)
		return true;
	else
        return false;
}

void AudioPassthruPrivate::restoreDefaultPlaybackDevice()
{
	int timedOut = IS_FALSE;
	if (killProcessingThread(&timedOut) != OKAY || timedOut)
		return;
	int status = 0;
	const auto restored = sndDevicesRestoreDefaultDevice(hp_sndDevices_, &status);
	ez::trace::line(L"route stop restore=%d status=%d", restored, status);
}

int AudioPassthruPrivate::setTargetedRealPlaybackDevice(const std::wstring sound_device_guid)
{
	// Only explicit selection calls this method. Recheck the device immediately before persisting it.
	if (hp_sndDevices_ == nullptr || sound_device_guid.empty() || sound_device_guid.size() >= PT_MAX_GENERIC_STRLEN)
		return(NOT_OKAY);

	auto* handle = reinterpret_cast<sndDevicesHdlType*>(hp_sndDevices_);
	ez::trace::line(L"setTargeted request id=%ls totalNumDevices=%d", sound_device_guid.c_str(), handle->totalNumDevices);
	for (int index = 0; index < handle->totalNumDevices; ++index)
	{
		if (sound_device_guid != handle->pwszID[index])
			continue;

		DWORD state = 0;
		if (handle->pAllDevices[index] == nullptr || FAILED(handle->pAllDevices[index]->GetState(&state)))
			return(NOT_OKAY);
		const ez::endpoint::Candidate candidate{
			handle->pwszID[index], handle->deviceFriendlyName[index], state == DEVICE_STATE_ACTIVE,
			index == handle->dfxDeviceNum, handle->deviceNumChannel[index] >= 2,
			handle->deviceIsSafeRender[index] ? ez::endpoint::Driver::other : ez::endpoint::Driver::unresolved
		};
		ez::trace::line(L"setTargeted matched index=%d id=%ls usable=%d", index, handle->pwszID[index], (int)ez::endpoint::usable(candidate));
		if (!ez::endpoint::usable(candidate))
			return(NOT_OKAY);

		int timedOut = IS_FALSE;
		if (killProcessingThread(&timedOut) != OKAY || timedOut)
			return(NOT_OKAY);

		if (sndDevicesWriteToRegistry(hp_sndDevices_, REG_CURRENT_USER,
			SND_DEVICES_REGISTRY_USER_SELECTED_PLAYBACK_WIDE, handle->pwszID[index]) != OKAY)
			return(NOT_OKAY);

		handle->playbackDeviceIsUnavailable = FALSE;
		return(OKAY);
	}

	return(NOT_OKAY);
}
