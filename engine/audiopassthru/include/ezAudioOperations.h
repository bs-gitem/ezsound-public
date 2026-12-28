#pragma once

#include <atomic>
#include <vector>
#include <windows.h>
#include <mmreg.h>
#include "EZEdition.h"

namespace ez { namespace audio {

template<class Init, class Cleanup, class Worker>
unsigned long runWithCom(Init init, Cleanup cleanup, Worker worker)
{
	const auto status = init();
	if (status < 0)
		return static_cast<unsigned long>(status);
	struct Session
	{
		Cleanup& end;
		~Session() { end(); }
	} session{cleanup};
	return worker();
}

template<class Client>
auto changeStreams(Client& capture, Client& render, bool start) -> decltype(capture.Start())
{
	if (start)
	{
		const auto captureStatus = capture.Start();
		if (captureStatus < 0)
			return captureStatus;
		const auto renderStatus = render.Start();
		if (renderStatus < 0)
			capture.Stop();
		return renderStatus;
	}
	const auto captureStatus = capture.Stop();
	const auto renderStatus = render.Stop();
	return captureStatus < 0 ? captureStatus : renderStatus;
}

template<class Format>
bool sameFrameLayout(const Format& before, const Format& after)
{
	return before.nChannels == after.nChannels && before.nSamplesPerSec == after.nSamplesPerSec &&
		before.wBitsPerSample == after.wBitsPerSample && before.nBlockAlign == after.nBlockAlign &&
		before.wFormatTag == after.wFormatTag;
}

// True when a shared-mode mix format is 32-bit float PCM (the capture path reads samples as float).
inline bool isFloatMixFormat(const WAVEFORMATEX* format)
{
	if (format == nullptr)
		return false;
	if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
		return format->wBitsPerSample == 32;
	if (format->wFormatTag != WAVE_FORMAT_EXTENSIBLE || format->cbSize < 22)
		return false;
	// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, spelled out so no GUID definition has to be linked.
	static const GUID floatSubtype = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
	return format->wBitsPerSample == 32 &&
		IsEqualGUID(reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format)->SubFormat, floatSubtype) != FALSE;
}

// Frames the render endpoint can accept now, in capture-rate frames.
inline unsigned renderSpaceFrames(unsigned bufferFrames, unsigned padding, unsigned upsampleRatio)
{
	return upsampleRatio == 0 || padding >= bufferFrames ? 0u : (bufferFrames - padding) / upsampleRatio;
}
// Compute the same bounds at stream setup and while draining the capture queue.
template<class Devices>
unsigned frameCapacity(const Devices& devices)
{
	const unsigned captureChannels = devices.wfxCapture.nChannels;
	const unsigned renderChannels = devices.wfxPlayback.nChannels;
	const unsigned ratio = devices.upsampleRatio;
	const unsigned storageChannels = ratio > 1 && renderChannels > captureChannels
		? renderChannels : captureChannels;
	const unsigned capture = devices.captureBufAllocSize / storageChannels;
	const unsigned render = devices.playbackBufAllocSize / renderChannels / ratio;
	const unsigned allocated = capture < render ? capture : render;
	const unsigned endpoint = devices.bufferFrameSizePlayback / ratio;
	return allocated < endpoint ? allocated : endpoint;
}

inline unsigned fifoCapacity(unsigned rate, unsigned frameCapacity)
{
	return rate / 2 > 2 * frameCapacity ? rate / 2 : 2 * frameCapacity;
}

// Shared event-driven streams take duration 0 and periodicity 0 (IAudioClient::Initialize).
// One call only. A failed Initialize leaves the IAudioClient unusable, so a second call on it
// would return AUDCLNT_E_ALREADY_INITIALIZED and hide the first error. The caller logs this
// HRESULT and fails the setup. The owner re-runs the whole setup on a fresh client after a device change.
template<class Client, class Mode, class Format>
auto initializeSharedEvent(Client& client, Mode mode, unsigned long flags, const Format* format)
	-> decltype(client.Initialize(mode, flags, 0LL, 0LL, format, nullptr))
{
	return client.Initialize(mode, flags, 0LL, 0LL, format, nullptr);
}

// Bounded FIFO of interleaved float frames between the capture endpoint and the render endpoint.
// A full FIFO drops the NEWEST frames and counts them. It never reports an error.
class FrameFifo
{
public:
	void configure(unsigned channels, unsigned capacityFrames)
	{
		channels_ = channels;
		capacity_ = channels == 0 ? 0 : capacityFrames;
		data_.assign(static_cast<size_t>(channels_) * capacity_, 0.0f);
		head_ = count_ = 0;
	}
	bool configuredFor(unsigned channels, unsigned capacityFrames) const
	{
		return channels_ == channels && capacity_ == capacityFrames;
	}
	void clear() { head_ = count_ = 0; }
	// samples == nullptr means silence.
	unsigned push(const float* samples, unsigned frames)
	{
		const unsigned room = capacity_ - count_;
		const unsigned take = frames < room ? frames : room;
		for (unsigned f = 0; f < take; ++f)
		{
			const size_t slot = static_cast<size_t>((head_ + count_ + f) % capacity_) * channels_;
			for (unsigned c = 0; c < channels_; ++c)
				data_[slot + c] = samples ? samples[static_cast<size_t>(f) * channels_ + c] : 0.0f;
		}
		count_ += take;
		dropped_ += frames - take;
		return take;
	}
	unsigned pop(float* out, unsigned maxFrames)
	{
		const unsigned take = maxFrames < count_ ? maxFrames : count_;
		for (unsigned f = 0; f < take; ++f)
		{
			const size_t slot = static_cast<size_t>((head_ + f) % capacity_) * channels_;
			for (unsigned c = 0; c < channels_; ++c)
				out[static_cast<size_t>(f) * channels_ + c] = data_[slot + c];
		}
		head_ = capacity_ == 0 ? 0 : (head_ + take) % capacity_;
		count_ -= take;
		return take;
	}
	unsigned size() const { return count_; }
	unsigned channels() const { return channels_; }
	unsigned long long dropped() const { return dropped_; }
private:
	std::vector<float> data_;
	unsigned channels_ = 0, capacity_ = 0, head_ = 0, count_ = 0;
	unsigned long long dropped_ = 0;
};

// One capture step. Move every packet that waits at the capture endpoint into the FIFO and release
// it at once (the endpoint buffer is finite). Then move what the render endpoint can take now into
// `out`. A packet larger than the render space is split over several calls. Nothing is rejected.
// Endpoint supplies: nextPacketSize(unsigned*), getBuffer(const float**, unsigned*, unsigned long*), release(unsigned).
// backlog is true when frames stay in the FIFO for the next call.
template<class Endpoint, class OnPacket>
long pumpCapture(Endpoint& endpoint, FrameFifo& fifo, float* out, unsigned& captured,
	unsigned frameCapacity, unsigned renderSpace, unsigned long silentFlag, OnPacket onPacket, bool& backlog)
{
	unsigned length = 0;
	long hr = endpoint.nextPacketSize(&length);
	if (hr < 0)
		return hr;
	while (length > 0)
	{
		const float* data = nullptr;
		unsigned frames = 0;
		unsigned long flags = 0;
		hr = endpoint.getBuffer(&data, &frames, &flags);
		if (hr < 0)
			return hr;
		if (frames == 0)
			break;
		onPacket(frames, flags);
		fifo.push((flags & silentFlag) ? nullptr : data, frames);
		hr = endpoint.release(frames);
		if (hr < 0)
			return hr;
		hr = endpoint.nextPacketSize(&length);
		if (hr < 0)
			return hr;
	}
	const unsigned room = frameCapacity > captured ? frameCapacity - captured : 0;
	const unsigned space = renderSpace > captured ? renderSpace - captured : 0;
	captured += fifo.pop(out + static_cast<size_t>(captured) * fifo.channels(), room < space ? room : space);
	backlog = fifo.size() > 0;
	return 0;
}

// Device-change notices arrive on an OS callback thread. The callback only bumps the 64-bit
// generation. The owner thread alone keeps the pause state, so no plain flag is shared.
// The owner calls beginAttempt() before each worker start. A failed attempt pauses at THAT
// generation, so a notice that arrived while the worker ran or failed still allows the next retry.
class DeviceChangeGate
{
public:
	void notify() { generation_.fetch_add(1, std::memory_order_acq_rel); }
	void beginAttempt() { attemptStart_ = generation_.load(std::memory_order_acquire); }
	void pauseAfterAttempt() { pausedAt_ = attemptStart_; }
	bool retryAllowed() const { return generation_.load(std::memory_order_acquire) != pausedAt_; }
	unsigned long long generation() const { return generation_.load(std::memory_order_acquire); }
private:
	std::atomic<unsigned long long> generation_{0};
	unsigned long long attemptStart_ = 0;
	unsigned long long pausedAt_ = 0;
};

// The thread that made the owed CoInitialize owns the whole teardown. 0 means no CoInitialize is owed.
inline bool comOwnerMatches(unsigned long owner, unsigned long current)
{
	return owner == 0 || owner == current;
}

// The one Windows call the engine start makes that a fixture must replace: the device enumerator factory.
// Production keeps the default (CoCreateInstance). A test installs a fake and restores the default after.
struct SystemCalls
{
	long (*createEnumerator)(const GUID& clsid, const GUID& iid, void** out) =
		[](const GUID& clsid, const GUID& iid, void** out) -> long { return CoCreateInstance(clsid, nullptr, CLSCTX_ALL, iid, out); };
};
inline SystemCalls& systemCalls() { static SystemCalls calls; return calls; }

// Transactional engine start. Ops supplies (status 0 = success, else a failure code):
//   comInit() -> bool (true when a CoUninitialize is owed), reinit(), createEnumerator(),
//   registerCallback(), releaseEnumerator(), releaseObjects(), comUninit(), markOwner().
// Every failure rolls back what was made, in reverse order, while COM is still active.
template<class Ops>
long startOwner(Ops& ops)
{
	const bool comOwed = ops.comInit();
	auto fail = [&](long status, bool enumerator) {
		if (enumerator)
			ops.releaseEnumerator();
		ops.releaseObjects();
		if (comOwed)
			ops.comUninit();
		return status;
	};
	long status = ops.reinit();
	if (status != 0)
		return fail(status, false);
	status = ops.createEnumerator();
	if (status != 0)
		return fail(status, false);
	status = ops.registerCallback();
	if (status != 0)
		return fail(status, true);
	if (comOwed)
		ops.markOwner();
	return 0;
}

// Whole teardown on the thread that started the engine. Off that thread nothing is touched.
// Ops supplies: onOwnerThread(), releaseObjects(), unregister(), releaseEnumerator(), uninitialize().
template<class Ops>
bool teardownOnOwner(Ops& ops)
{
	if (!ops.onOwnerThread())
		return false;
	ops.releaseObjects();
	ops.unregister();
	ops.releaseEnumerator();
	ops.uninitialize();
	return true;
}
}}
