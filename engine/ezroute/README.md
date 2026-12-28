# Own audio route (test)

The setting is off by default in both editions. The Sound Enhancer page labels it **test, unproven**. With the setting off, the route starts no worker or stream and changes no session. Startup can still recover a journal left by an earlier run.

`trialSilencing` in `Route.h` is `none`. An enabled switch therefore reports a failure and leaves the original audio alone. A separate Windows trial must determine whether session mute preserves full-level capture or whether volume 0.001 yields a recoverable attenuated capture. The 0.001 strategy uses the earlier session volume divided by 0.001 as make-up gain. It requires float capture and a common make-up gain for the captured tree. The adapter drops capture packets still queued in WASAPI at the gain change. Verify session volume readback as part of this trial. The current code tries 48 kHz stereo float as its product format.

## Playback and recovery

The multimedia default is the source and the sole shared-mode render destination. The route uses one 48 kHz stereo process-loopback capture and one input of the software mixer for each admitted tree. It processes the summed listening bus in blocks of up to 256 frames using the relay DSP. The DSP gate rejects the route while the normal engine or another relay owns the DSP.

Among eligible process trees, the eight lowest root PIDs are admitted. A root is the highest eligible PID with an active source session in that tree. Descendants share that input. The route excludes its own tree and its ancestors, trees with active sessions on another render endpoint, system sounds and sessions with ambiguous ownership. It reports the number above the limit. Extra trees stay on the original output. Session inventories combine initial endpoint enumeration with session creation notifications.

The route waits for fresh, non-silent capture samples and a primed mixer input. It records the previous mute and volume, writes the journal to disk, applies the chosen silencing method, then fades in. A normal stop fades out and stops render before returning the originals. The control worker admits and releases apps individually. A new app joins once it has audible data and a primed input. Silent packets keep that input alive, and an inactive session can pause without stopping the others. A capture fault releases that app. Loss of the watchdog or the output, including a default device or power change, stops render and triggers recovery. Windows scheduling and API stalls can delay cleanup.

The watchdog is another process of the same executable. It waits on a restricted inherited handle to the route process and attempts restoration as soon as Windows signals the handle. The route requires a ready watchdog before silencing anything. A watchdog in a job must confirm that its innermost job allows breakaway and has no kill-on-close limit. If the watchdog cannot start or confirm these limits, the route refuses to silence new sessions and saved entries can be retried at startup. Read 2026-12-29. [Microsoft Windows job documentation](https://github.com/MicrosoftDocs/win32/blob/docs/desktop-src/ProcThread/job-objects.md) Recovery reads the entire checksummed journal before touching sessions. It first looks for the original endpoint, session instance ID, PID and process creation time. Once that instance is gone, recovery waits for a unique session on the same endpoint with the same Windows session identifier. It compares and restores only the mute or volume that the route changed. Windows keeps rendering-session levels across restarts. If another app instance shares the identifier, or an unplugged endpoint prevents access, the saved entry stays on disk. Old entries without a session identifier can recover only while the original instance is available. Windows exposes separate read and write calls, so simultaneous edits to the same property can still race.

The running route retries waiting entries, and the Sound Enhancer page retries them while the route is stopped. Starting EZ Sound also attempts recovery. If EZ Sound never runs again and the watchdog cannot restore an absent app before it exits, use Windows Volume Mixer to restore that app's level when it plays again. Read 2026-12-29. [Microsoft session identifier documentation](https://github.com/MicrosoftDocs/sdk-api/blob/docs/sdk-api-src/content/audiopolicy/nf-audiopolicy-iaudiosessioncontrol2-getsessionidentifier.md) · [Microsoft audio session documentation](https://github.com/MicrosoftDocs/win32/blob/docs/desktop-src/CoreAudio/audio-sessions.md)

## Calculated delay at 48 kHz

| Stage | Delay contribution |
|---|---|
| Process capture | A 480-frame WASAPI packet represents 10.00 ms. The route pushes chunks of at most 240 frames, or 5.00 ms, without assuming that this changes WASAPI packet timing. |
| Control and render polling | The control worker requests 2 ms and the render worker requests 1 ms. Scheduling and API time are unmeasured. |
| Mixer and rate matching | Reserve of 240 + 16 + 192 + 16 = 464 frames, or 9.67 ms beyond the current output block. |
| Relay DSP | Up to 256 frames per call, or 5.33 ms of samples. It adds no separately queued block. Processing time and group delay are unmeasured. |
| Shared render | 240 frames minimum, or 5.00 ms. The target accounts for a Windows engine period plus one render poll. A 10 ms engine period gives 528 frames or 11.00 ms. The target is capped at 960 frames. |
| Handoff | The gain ramp remains 480 frames or 10.00 ms. It affects transitions. |

With 480-frame capture packets and a 10 ms engine period, the budget is about 33.67 ms before unmeasured processing, scheduling and endpoint delays. Even with the 5 ms minimum render target the same model gives 27.67 ms. A 20 ms budget is unproven. Smaller tested mixer reserves through 416 frames starved with 480-frame bursts, drift up to 500 ppm and occasional 2 ms packet delays. The 464-frame reserve passed that portable model. Windows playback and end-to-end latency are unmeasured.

The control worker owns inventory, capture, session levels and the recovery journal. The render worker consumes prepared audio and settings and acknowledges mixer slot resets before reuse. Once WASAPI is set up, the render loop uses preallocated audio buffers.

## Windows support and sources

Microsoft's sample and activation-parameter documentation list build **20348**. The activation-function remarks say **20438**. The route refuses builds below 20348 and fails safely if activation fails. The lowest working build for an actual installation remains **UNPROVEN**. Read 2026-12-29. [Microsoft sample](https://github.com/microsoft/Windows-classic-samples/tree/main/Samples/ApplicationLoopback) · [Activation parameters](https://github.com/MicrosoftDocs/sdk-api/blob/docs/sdk-api-src/content/audioclientactivationparams/ns-audioclientactivationparams-audioclient_activation_params.md) · [Activation function](https://github.com/MicrosoftDocs/sdk-api/blob/docs/sdk-api-src/content/mmdeviceapi/nf-mmdeviceapi-activateaudiointerfaceasync.md)

Microsoft documents that loopback uses shared mode and that trusted audio drivers prevent capture of protected content. A protected or exclusive stream may provide no usable samples, and an exclusive client can prevent the route's shared render stream from opening. The route requires captured samples before silencing and returns the originals if capture fails. Mixed protected and ordinary audio in one process tree cannot be identified from the captured PCM alone. Product observations remain **UNPROVEN**. Read 2026-12-29. [Microsoft loopback documentation](https://github.com/MicrosoftDocs/win32/blob/docs/desktop-src/CoreAudio/loopback-recording.md)

Microsoft notes that process loopback spans endpoints and that session enumeration alone can miss newly created sessions. Read 2026-12-29. [Microsoft sample](https://github.com/microsoft/Windows-classic-samples/tree/main/Samples/ApplicationLoopback) · [Session enumerator documentation](https://github.com/MicrosoftDocs/sdk-api/blob/docs/sdk-api-src/content/audiopolicy/nf-audiopolicy-iaudiosessionmanager2-getsessionenumerator.md)

The reusable spike WASAPI and process-launch code is AGPL-3.0-only. The software mixer, relay DSP and new integration code are AGPL-3.0-or-later. The optional Personal controller code is AGPL-3.0-only. Microsoft documentation was used as a reference.

## Verification

`windows-check.ps1` builds both editions from the source checkout and runs the packaged portable suite and native fixtures, including a silent start/stop with the fake route. It requires Visual Studio 2022 v143, a current SDK with `audioclientactivationparams.h`, CMake 3.21 or newer, Python, and the existing build script's prerequisites. The Windows build, Windows watchdog and Windows playback remain **UNPROVEN**. The separate opt-in sound script in the source spike folder was not run.

`test_route.py` compiles disposable copies of the product code for the red and green fault checks. The ThreadSanitizer run exercises concurrent start, stop, settings publication and device events. See `TEST-EVIDENCE.txt`.
