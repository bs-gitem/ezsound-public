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
#include <Avrt.h>

#include "slout.h"
#include "mry.h"
#include "u_sndDevices.h"
#include "sndDevices.h"
#include "ezRouteTrace.h"
#include "ezAudioOperations.h"

/*
 * FUNCTION: sndDevicesDoCapture()
 * DESCRIPTION: Captures audio buffers from specified capture device.
 * Returns fp_buffer to use to do audio processing in place.
 * *ip_numSampleSets will contain the number of sample sets in the buffer
 * and **pp_wfxDfx contains the format of the buffer.
 */
int PT_DECLSPEC sndDevicesDoCapture(PT_HANDLE *hp_sndDevices, float **fpp_buffer, int *ip_numSampleSets, WAVEFORMATEX **pp_wfxDfx, int *ip_resultFlag)
{
	struct sndDevicesHdlType *cast_handle;
	HRESULT hr = S_OK;
	UINT32 numFramesQueuedUpToPlay;
	UINT32 numFramesQueuedUpToPlayReferencedToCapture; // Corrected for samp rate difference.


	UINT32 loopsize, index;
	UINT32 i;
	int numCaptureChannels;
	int numPlaybackChannels;
	UINT32 numDesiredCaptureFrames;
	ULONGLONG firstCapturedAt=0;
	int i_playback_index;
	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	if(cast_handle->pAudioClientCapture == NULL) SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_CAPTURE_CLIENT)
	if(cast_handle->pAudioClientPlayback == NULL) SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_PLAYBACK_CLIENT)
	if(cast_handle->pAudioCaptureLoopback == NULL) SND_DEVICES_SET_STATUS_AND_RETURN_OK(SND_DEVICES_NULL_LOOPBACK_CLIENT)

	cast_handle->capturedFramesCount = 0; // Probably want to maintain and not zero this value.

	numCaptureChannels = cast_handle->wfxCapture.nChannels;
	numPlaybackChannels = cast_handle->wfxPlayback.nChannels;
	if (numCaptureChannels <= 0 || numPlaybackChannels <= 0 ||
		cast_handle->captureBufAllocSize <= 0 || cast_handle->playbackBufAllocSize <= 0)
		return NOT_OKAY;

	*fpp_buffer = NULL;
	*ip_numSampleSets = 0;
	*pp_wfxDfx = NULL;

	// Packet source for ez::audio::pumpCapture().
	struct LoopbackEndpoint
	{
		IAudioCaptureClient* client;
		long nextPacketSize(unsigned* frames) { return client->GetNextPacketSize(reinterpret_cast<UINT32*>(frames)); }
		long getBuffer(const float** data, unsigned* frames, unsigned long* packetFlags)
		{
			BYTE* bytes = nullptr;
			DWORD got = 0;
			const HRESULT result = client->GetBuffer(&bytes, reinterpret_cast<UINT32*>(frames), &got, nullptr, nullptr);
			*data = reinterpret_cast<const float*>(bytes);
			*packetFlags = got;
			return result;
		}
		long release(unsigned frames) { return client->ReleaseBuffer(frames); }
	} loopback{cast_handle->pAudioCaptureLoopback};

	// Repeat this loop until we have enough frames to fill the specified playback buffer space.
	do
	{
		// If the device callbacks or an external call has thrown the stop flag, exit this thread.
		if( cast_handle->stopAudioCaptureAndPlaybackLoop == 1 )
		{
			*ip_numSampleSets = 0;
			*ip_resultFlag = SND_DEVICES_CAPTURE_FORCED_EXIT;
			return(OKAY);
		}

		const HANDLE ready[] {cast_handle->captureReady,cast_handle->playbackReady};
		// Retain a bounded wake when the output is paused or a device is lost.
		if (WaitForMultipleObjects(2,ready,FALSE,5) == WAIT_FAILED) {
			hr = HRESULT_FROM_WIN32(GetLastError());
			goto Exit;
		}

		// Check for bad value to upsample ratio, was happening when some Bluetooth devices were added or removed (11/25/15).
		if( (cast_handle->upsampleRatio <= 0) || (cast_handle->upsampleRatio > 16) )
		{/*
			*ip_numSampleSets = 0;
			*ip_resultFlag = SND_DEVICES_CAPTURE_ERROR;
			return(OKAY); */

			SLOUT_FIRST_LINE(L"sndDevicesDoCapture():: upsampleRatio is out of range");
			cast_handle->upsampleRatio = 1;

		}

		// This call returns the number of frames still awaiting playback in the playback buffer
		hr = cast_handle->pAudioClientPlayback->GetCurrentPadding(&numFramesQueuedUpToPlay);
		if (FAILED(hr)) goto Exit;

		numFramesQueuedUpToPlayReferencedToCapture = numFramesQueuedUpToPlay/cast_handle->upsampleRatio;

        // Preserve endpoint capacity as jitter headroom, but keep the queue short.
        const UINT32 playbackCapacity=cast_handle->bufferFrameSizePlayback/cast_handle->upsampleRatio;
        const UINT32 targetMs=cast_handle->wfxCapture.nSamplesPerSec==48000 && cast_handle->wfxPlayback.nSamplesPerSec==48000 && numPlaybackChannels==2 && numCaptureChannels==2 ? 12 : 20;
        const UINT32 targetFrames=cast_handle->wfxCapture.nSamplesPerSec*targetMs/1000;
        const UINT32 usableCapacity=playbackCapacity<cast_handle->bufferFrameSizeCapture
            ?playbackCapacity:cast_handle->bufferFrameSizeCapture;
        const UINT32 queueTarget=targetFrames<usableCapacity/2?targetFrames:usableCapacity/2;
        if (numFramesQueuedUpToPlayReferencedToCapture==0)
        {
            numDesiredCaptureFrames=queueTarget;
            cast_handle->playbackIsActive=SND_DEVICES_PLAYBACK_IS_STOPPED;
            if (!cast_handle->playbackStreamIsTemporarilyPaused)
            {
                if (cast_handle->packetStats.packets) ++cast_handle->packetStats.playbackStarvations;
                hr=cast_handle->pAudioClientPlayback->Stop();
                if (FAILED(hr)) goto Exit;
                cast_handle->playbackStreamIsTemporarilyPaused=1;
            }
        }
        else
        {
            cast_handle->playbackIsActive=SND_DEVICES_PLAYBACK_IS_ACTIVE;
            if (cast_handle->playbackStreamIsTemporarilyPaused)
            {
                hr=cast_handle->pAudioClientPlayback->Start();
                if (FAILED(hr)) goto Exit;
                cast_handle->playbackStreamIsTemporarilyPaused=0;
            }
            numDesiredCaptureFrames=numFramesQueuedUpToPlayReferencedToCapture>=queueTarget
                ?0:queueTarget-numFramesQueuedUpToPlayReferencedToCapture;
        }

		if( numDesiredCaptureFrames == 0 || (firstCapturedAt && GetTickCount64()-firstCapturedAt>=12) )
			goto DoneGrabbingFrames;

		const UINT32 frameCapacity = ez::audio::frameCapacity(*cast_handle);
		const UINT32 renderSpace = ez::audio::renderSpaceFrames(cast_handle->bufferFrameSizePlayback,
			numFramesQueuedUpToPlay, cast_handle->upsampleRatio);
		const UINT32 fifoFrames = ez::audio::fifoCapacity(cast_handle->wfxCapture.nSamplesPerSec, frameCapacity);
		if (!cast_handle->captureFifo.configuredFor(numCaptureChannels, fifoFrames))
		{
			*ip_resultFlag = SND_DEVICES_CAPTURE_FORCED_EXIT;
			return OKAY;
		}

		bool backlog = false;
		hr = ez::audio::pumpCapture(loopback, cast_handle->captureFifo, cast_handle->fCaptureBuf,
			cast_handle->capturedFramesCount, frameCapacity, renderSpace, AUDCLNT_BUFFERFLAGS_SILENT,
			[&](unsigned frames, unsigned long packetFlags) {
				auto& stats = cast_handle->packetStats;
				if (stats.packets && (packetFlags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY))
					++stats.discontinuities;
				if (packetFlags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) ++stats.timestampErrors;
				if (packetFlags & AUDCLNT_BUFFERFLAGS_SILENT)
				{
					stats.silentFrames += frames;
					cast_handle->playbackIsActive = SND_DEVICES_PLAYBACK_IS_STOPPED;
				}
				++stats.packets;
			}, backlog);
		if (FAILED(hr)) goto Exit;
		if (cast_handle->capturedFramesCount > 0 && !firstCapturedAt) firstCapturedAt = GetTickCount64();
		if (backlog)
			goto DoneGrabbingFrames; // Render is full. The rest stays in the FIFO for the next call.

		// Check to see if we are in the case where no more capture frames are coming in and we need to playout the rest of the playback buffer.
		hr = cast_handle->pAudioClientPlayback->GetCurrentPadding(&numFramesQueuedUpToPlay);
		if (FAILED(hr)) goto Exit;

		// If we are not in startup mode (numFramesQueuedUpToPlay !=  0) and  playback buffer has shrunk to 1/4 or less desired size
		// and no more capture buffers are coming in, transfer remaining capture buffers to playback.
		if( (numFramesQueuedUpToPlay != 0) && (cast_handle->capturedFramesCount > 0) && (numFramesQueuedUpToPlay/cast_handle->upsampleRatio) <= queueTarget/2 )
			goto DoneGrabbingFrames;

	} while( cast_handle->capturedFramesCount < numDesiredCaptureFrames ); // This loop has a sleep to allow capture buffers to build up.

DoneGrabbingFrames :

	// Correct number of playback frame for sample rate difference.
	cast_handle->playbackFrameCount = cast_handle->upsampleRatio * cast_handle->capturedFramesCount;

	// We should now have enough audio data to fill playback buffer
	if( cast_handle->capturedFramesCount > 0 )
	{
		loopsize = cast_handle->capturedFramesCount * numCaptureChannels;

		// If channels don't match, correctly fill playback buffer.
		//Ordering for 5.1 is: Front Left, Front Right, Front Center, Low Frequency, Back Left, Back Right
		//Ordering for 7.1 is: Front Left, Front Right, Front Center, Low Frequency, Back Left, Back Right, Side Left, Side Right
		// With current implementation, the only case we hit here should be 6 channel capture, 8 channel playback.
		// Note, with added 5.1 and 7.1 support we shouldn't ever hit this case.
		if( numCaptureChannels != numPlaybackChannels )
		{
			if( numCaptureChannels == 6 )
			{
				// For now we will always assume capture device has 6 channels.
				index = 0;
				if( numPlaybackChannels == 2 ) // Stereo
				{
					for(i=0; i<loopsize; i += numCaptureChannels) // Index through frames (sample sets)
					{
							cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i];
							index++;
							cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 1];
							index++;
					}
				}
				else if( numPlaybackChannels == 4 )	// Quad
				{
					for(i=0; i<loopsize; i += numCaptureChannels) // Index through frames (sample sets)
					{
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 1];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 4];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 5];
						index++;
					}
				}
				else if( numPlaybackChannels == 8 )	// 7.1 (eight channel)
				{
					for(i=0; i<loopsize; i += numCaptureChannels) // Index through frames (sample sets)
					{
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 1];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 2];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 3];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 4];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 5];
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 4]; // Fill side channels with back channels
						index++;
						cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 5];
						index++;
					}
				}
			} // End of numCaptureChannels == 6
			else if( (numPlaybackChannels == 4) && (numCaptureChannels == 2) )
			{
				index = 0;
				for(i=0; i<loopsize; i += numCaptureChannels) // Index through frames (sample sets)
				{
					cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i];
					index++;
					cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 1];
					index++;
					cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i];
					index++;
					cast_handle->fPlaybackBuf[index] = cast_handle->fCaptureBuf[i + 1];
					index++;
				}
			}
			// Since we are not able to playback to mono devices correctly (bluetooth problem) we simply fill the playback buffer with zeros
			else if (numPlaybackChannels == 1)
			{
				if (SND_DEVICES_MONO_BUG_FORCE_SILENCE)
				{
					for (i_playback_index = 0; i_playback_index < cast_handle->playbackBufAllocSize; i_playback_index++)
					{
						cast_handle->fPlaybackBuf[i_playback_index] = (realtype)0.0;
					}
				} else
				{
					// TODO: Handle mono playback correctly. The code below doesn't work well.
					if (numCaptureChannels == 2)
					{
						index = 0;
						for (i = 0; i<loopsize; i += numCaptureChannels) // Index through frames (sample sets)
						{
							cast_handle->fPlaybackBuf[index] = (cast_handle->fCaptureBuf[i] + cast_handle->fCaptureBuf[i + 1]) / (realtype)2.0;
							index++;
						}
					}
				}
			}
		}
		else	// Channel sizes match, just do a straight copy.
		{
			for(i=0; i<loopsize; i++)
				cast_handle->fPlaybackBuf[i] = cast_handle->fCaptureBuf[i];
		}
	}

	// We now exit the capture loop with the playback buffers ready for processing
	// They are at 44.1 or 48khz but at the playback devices channel format.
	*fpp_buffer = cast_handle->fPlaybackBuf;

	*ip_numSampleSets = cast_handle->capturedFramesCount;

	*pp_wfxDfx = &(cast_handle->wfxDfxProcessing);

Exit:
	if(hr == S_OK)
		*ip_resultFlag = SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS;
	else
		*ip_resultFlag = SND_DEVICES_CAPTURE_ERROR;

	return(OKAY);
}

/*
 * FUNCTION: sndDevicesStartStopCapture()
 * DESCRIPTION: Allows starting or stopping audio capture. Note that after capture stops, existing buffers
 * that remain queued up for the playback buffer will playout and then playback will stop also.
 */
int PT_DECLSPEC sndDevicesStartStopCapture(PT_HANDLE *hp_sndDevices, int i_startStopFlag)
{
	struct sndDevicesHdlType *cast_handle;
	HRESULT hr;

	cast_handle = (struct sndDevicesHdlType *)hp_sndDevices;

	if (cast_handle == NULL)
		return(NOT_OKAY);

	if (cast_handle->pAudioClientCapture == nullptr || cast_handle->pAudioClientPlayback == nullptr)
		return NOT_OKAY;

	const bool start = i_startStopFlag == SND_DEVICES_START_CAPTURE;
	if (!start && i_startStopFlag != SND_DEVICES_STOP_CAPTURE)
		return NOT_OKAY;
	if (!start)
		cast_handle->stopAudioCaptureAndPlaybackLoop.store(1);
	hr = ez::audio::changeStreams(*cast_handle->pAudioClientCapture,
		*cast_handle->pAudioClientPlayback, start);
	if (FAILED(hr))
	{
		cast_handle->function_status = hr;
		return NOT_OKAY;
	}

	return(OKAY);
}
