# ezmixer

A software mixer for monitoring and streaming. Up to 8 stereo inputs, 2 stereo buses: Personal (what the user hears) and Audience (what the stream hears).

The own-audio playback route mixes captured apps with this module. It uses standard C++17 and is licensed under AGPL-3.0-or-later.

## Interface

`SoftMixer.h` is the whole interface. All audio is interleaved stereo float32 at 48 kHz.

```cpp
ez::softmix::Config config;
config.inputs[5].packetFrames = 480;   // the largest normal push() for this input
config.outputFrames = 480;             // the largest normal process() block
ez::softmix::SoftMixer mixer(config);  // the only call that allocates or throws

mixer.setGain(5, Bus::personal, 0.8f); // any thread
mixer.setMute(5, Bus::audience, true);
mixer.push(5, captured, frames);       // the capture thread of input 5
mixer.process(personal, audience, n);  // the one output thread
```

- **Threads.** Settings and statistics: any thread. `push`: one thread per input. `process`: one thread. Nothing waits or locks.
- **Start state.** Every send starts at gain 0. Nothing reaches the stream before the caller asks for it.
- **Gain.** Linear, 0 to 4 (about +12 dB). For the present 0 to 100 percent, pass `percent / 100`. A bad value is refused and changes nothing.
- **Mute** keeps the gain. It is per input and per bus.
- **Ramps.** Each gain, mute and master change takes 10 ms and ends on the exact value. Two settings made together can start one block apart.
- **End.** Stop every thread that uses the mixer before you destroy it.

## Clip rule

The mixer never clips and never limits. A sum above full scale leaves `process` unchanged, and `overFullScaleSamples(bus)` counts it.
The caller decides what happens next. The present path has a limiter at 0.98 (`engine/fxsound/Source/EZLiveMix.cpp:278-304`); keep it after `process`, or the output device or Windows will deal with the peaks.

An input sample that is NaN, infinite or beyond +/-1,000,000 becomes 0 and is counted in `badSamples`.

## Clocks and delay

**Own clock** (`ownClock = true`, the default). The input has a buffer and drift correction with a 32-tap resampler.

Reserve = `packetFrames + max(16, packetFrames / 32) + 208` frames. `SoftMixer::reserveFrames` gives it.
Delay from capture to the start of output = reserve + output block + 0 to 1 packet. Device buffers and the virtual device come on top.

| Packet | Output block | Reserve | Measured in the test |
|---|---|---|---|
| 480 | 480 | 704 (14.7 ms) | 1184 frames (24.7 ms) |
| 480 | 128 | 704 (14.7 ms) | 896 frames (18.7 ms) |
| 128 | 128 | 352 (7.3 ms) | 480 frames (10.0 ms) |

- Drift moves the queue. At +/-200 and +/-500 ppm with 480-frame packets and blocks it stayed between 690 and 1678 frames.
- Correction is at most 1000 ppm, which is a pitch change of 1.7 cents. Tested up to +/-500 ppm.
- With equal clocks the correction is normally exactly 0, and the input passes bit for bit after the start fade. With drift it is resampled, so it is not bit exact.
- With drift and packets as large as the block, the correction comes in waves, because the queue moves by one whole packet at a time.

**Shared clock** (`ownClock = false`). No added delay and no resampler. Push at least as many frames as the next `process` needs.

**Starvation.** An input that runs dry fades out over 5 ms and is then silent. Other inputs do not change. It returns with a 5 ms fade when its reserve is full again.

**Overflow.** If the output stops, the buffer fills and `push` drops whole packets. When the output runs again, the mixer skips the old audio, so the delay returns to normal.

## Limits

- Blocks and `packetFrames`: 1 to 4096 frames. A larger `process` block gives silence and returns false.
- A block larger than `outputFrames` works, but it can starve own-clock inputs once and then raises their delay.
- Both buses run on one output clock. If headphones and stream use different devices, one of them needs its own drift correction: send that bus through a second `SoftMixer` as one own-clock input. That adds its delay. There is no test for that pair.
- Not included: voice chat and VOD 1 to 3 mixes, separate left and right gains, a second Personal output, microphone sidetone, the per-source processing hook, a limiter and level meters.
- Cost here: 226 us mean and 477 us worst for 8 resampled inputs in a 10 ms block, on one core of a shared Linux machine. Not a Windows figure.

## Tests

```
python3 tests/run_tests.py
```

It takes about one minute on 4 cores and needs g++ with its sanitizers, and `nm`. It runs:

- every test, plain and with address and undefined-behaviour sanitizers;
- the one test that starts threads, with the thread sanitizer;
- a check that the compiled module refers to no lock or file function;
- 22 planted faults, each in a temporary copy of the source. The named test must fail.

The clocks and packets are simulated and arrive on time. Real devices, late packets, Windows and the sound itself are UNPROVEN. No Windows build was made.

## Integration changes

- Updated the overview to describe the mixer's monitoring and streaming role.
- Marked the legacy mixer-command, browser-gain and endpoint-guard notes as Personal-only for source exports.

## What must change later to use this module

Lines are from base commit `1d4a159`, relative to `src-0.4.0/ezSound/`. None of these files is changed here.

| File and lines | Change |
|---|---|
| `engine/fxsound/Project/FxSound_App.vcxproj:300` | Add `SoftMixer.cpp` next to `EZLiveMix.cpp`. |
| `engine/fxsound/Source/EZLiveMix.cpp:131-165` (`Input::drain`) | Pass captured frames to `push`, after the processing hook at `:155`. |
| `engine/fxsound/Source/EZLiveMix.cpp:184-276` (`RelayClock`) | The mixer's own-clock inputs replace it for these two buses. |
| `engine/fxsound/Source/EZLiveMix.cpp:342-393` (`Output::fill`, `submit`) | Take the block from `process`. Keep `finishBlock` (`:314-326`) for listening mute, limiter and meters. |
| `engine/fxsound/Source/EZLiveMix.cpp:465-488` (main loop) | Today each output asks for its own block size. `process` makes both buses at once, so one output must lead. |
| `engine/fxsound/Source/EZLiveMix.cpp:468` | Replace the gain polling with `setGain` and `setMute`. |
| `engine/fxsound/Source/EZLiveMix.h:44-47` | Extend `runLiveMix`, or add a new entry point beside it. |
| `engine/fxsound/Source/EZDriverMatrix.h:16-219` | Not needed for Personal and Audience. Still the only source of the other 4 mixes. |
| `src/EZConsole.h:13`, `:1545-1569` | `adoptMatrix` reads the start levels from the device. Read them from the saved profile instead. |
| `src/EZConsole.h:1701-1713` (`syncSend`) | Send gain and mute to the mixer instead of `driverMatrix->apply`. |
| `src/EZConsole.h:1785`, `:1935`, `:1886`, `:1994`, `:2527-2533`, `:2981` | Connect, vendor guard, profile lock and sidetone lock test `driverMatrix` or the vendor process. |
| `src/EZControllerRelays.h:73-83`, `:109-135` | The Personal relay and the microphone relay go: Personal comes from `process`, the microphone becomes input 5. |
| `engine/fxsound/Source/EZLiveMix.h:12` | The Personal relay capture name goes with the relay. |
| `src/AppRouter.h:68-77` | `endpointNameFor` must return the new virtual device names, and names for aux1 and aux2 if they get endpoints. |
| `src/EZConsole.h:2381-2384` | Uses `endpointNameFor` to find the strip of an endpoint. Check it with the new names. |
| `scripts/export_public.py:18-25` | The export works from an exclude list, so `engine/ezmixer` goes into the public edition unless it is added there. The owner decides. |
