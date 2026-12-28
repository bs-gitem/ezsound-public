// B2 + B4 regression fixtures for ezAudioOperations.h (EZS-013 review 0.4.2 findings 1-5, Codex job 9 follow-up).
// Every fake records the calls the production code makes, so a test goes red when an operation is skipped or reordered.
#include <windows.h>
#include <mmreg.h>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
#include "ezAudioOperations.h"

using namespace ez::audio;

static int failures = 0;
#define EXPECT(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// Finding 1: the shared-event Initialize is one call with duration 0, period 0 and the caller's flags.
struct FakeClient
{
	struct Call { int mode; unsigned long flags; long long duration; long long period; };
	std::vector<Call> calls;
	long result = 0;
	long Initialize(int mode, unsigned long flags, long long duration, long long period, const WAVEFORMATEX*, const void*)
	{
		calls.push_back({mode, flags, duration, period});
		return result;
	}
};

// Finding 2: a loopback endpoint that hands out queued packets. Sample value = running frame number, so order is checkable.
struct FakeEndpoint
{
	static constexpr unsigned channels = 2;
	std::vector<std::vector<float>> packets;
	std::vector<unsigned long> packetFlags;
	size_t next = 0;
	unsigned releases = 0;
	bool open = false;
	long failGetBuffer = 0;
	void addPacket(unsigned frames, unsigned& counter, unsigned long flags = 0)
	{
		std::vector<float> samples;
		for (unsigned f = 0; f < frames; ++f, ++counter)
			for (unsigned c = 0; c < channels; ++c)
				samples.push_back(static_cast<float>(counter));
		packets.push_back(samples);
		packetFlags.push_back(flags);
	}
	long nextPacketSize(unsigned* frames)
	{
		*frames = next < packets.size() ? static_cast<unsigned>(packets[next].size() / channels) : 0;
		return 0;
	}
	long getBuffer(const float** data, unsigned* frames, unsigned long* flags)
	{
		if (failGetBuffer) return failGetBuffer;
		open = true;
		*data = packets[next].data();
		*frames = static_cast<unsigned>(packets[next].size() / channels);
		*flags = packetFlags[next];
		return 0;
	}
	long release(unsigned) { open = false; ++releases; ++next; return 0; }
};

static const unsigned long kSilent = 0x2;

// Finding 4 and 5: an ordered recorder for the start and teardown transactions.
struct FakeLifecycle
{
	std::vector<std::string> log;
	bool comOwed = true;
	bool onOwner = true;
	int failAt = 0; // 1 reinit, 2 createEnumerator, 3 registerCallback
	bool comInit() { log.push_back("comInit"); return comOwed; }
	long reinit() { log.push_back("reinit"); return failAt == 1 ? 11 : 0; }
	long createEnumerator() { log.push_back("createEnumerator"); return failAt == 2 ? 12 : 0; }
	long registerCallback() { log.push_back("registerCallback"); return failAt == 3 ? 13 : 0; }
	void releaseEnumerator() { log.push_back("releaseEnumerator"); }
	void releaseObjects() { log.push_back("releaseObjects"); }
	void comUninit() { log.push_back("comUninit"); }
	void markOwner() { log.push_back("markOwner"); }
	bool onOwnerThread() { log.push_back("onOwnerThread"); return onOwner; }
	void unregister() { log.push_back("unregister"); }
	void uninitialize() { log.push_back("uninitialize"); }
};
static bool sameLog(const FakeLifecycle& f, const std::vector<std::string>& want) { return f.log == want; }

int main()
{
	WAVEFORMATEX fmt{};
	// Finding 1: one call, duration 0, period 0, flags kept. A failure returns its own HRESULT and is not retried.
	{
		FakeClient ok;
		EXPECT(initializeSharedEvent(ok, 0, 0x40000, &fmt) == 0);
		EXPECT(ok.calls.size() == 1 && ok.calls[0].duration == 0 && ok.calls[0].period == 0 && ok.calls[0].flags == 0x40000);
		FakeClient refused; refused.result = static_cast<long>(0x88890002);
		EXPECT(initializeSharedEvent(refused, 0, 0x40000, &fmt) == static_cast<long>(0x88890002)); // the first HRESULT is not masked
		EXPECT(refused.calls.size() == 1); // a second Initialize on the same client would be ALREADY_INITIALIZED
	}
	// Render space arithmetic.
	{
		EXPECT(renderSpaceFrames(480, 240, 1) == 240);
		EXPECT(renderSpaceFrames(480, 600, 1) == 0 && renderSpaceFrames(480, 0, 0) == 0);
		EXPECT(renderSpaceFrames(480, 0, 2) == 240);
	}
	// Finding 2: 481 frames into a 480-frame render buffer. All 481 arrive in order and no call fails.
	{
		FakeEndpoint ep; unsigned counter = 0;
		ep.addPacket(481, counter);
		FrameFifo fifo; fifo.configure(2, 4800);
		std::vector<float> rendered;
		float out[1000 * 2];
		bool backlog = false;
		unsigned long statusOr = 0;
		int calls = 0;
		do
		{
			unsigned captured = 0;
			const long hr = pumpCapture(ep, fifo, out, captured, 480, 480, kSilent, [](unsigned, unsigned long) {}, backlog);
			statusOr |= static_cast<unsigned long>(hr);
			EXPECT(captured <= 480);
			rendered.insert(rendered.end(), out, out + captured * 2);
			++calls;
		} while (backlog && calls < 10);
		EXPECT(statusOr == 0);                          // the worker never sees an error
		EXPECT(calls == 2 && rendered.size() == 481 * 2);
		bool ordered = rendered.size() == 481 * 2;
		for (unsigned f = 0; ordered && f < 481; ++f)
			ordered = rendered[f * 2] == static_cast<float>(f) && rendered[f * 2 + 1] == static_cast<float>(f);
		EXPECT(ordered);
		EXPECT(ep.releases == 1 && !ep.open);            // the endpoint buffer was given back
		EXPECT(fifo.dropped() == 0 && fifo.size() == 0);
	}
	// Finding 2: render has no room for several calls. Nothing is lost, order is kept, endpoint buffers are released at once.
	{
		FakeEndpoint ep; unsigned counter = 0;
		for (int i = 0; i < 5; ++i) ep.addPacket(100, counter);
		FrameFifo fifo; fifo.configure(2, 4800);
		float out[600 * 2];
		bool backlog = false;
		unsigned captured = 0;
		EXPECT(pumpCapture(ep, fifo, out, captured, 480, 0, kSilent, [](unsigned, unsigned long) {}, backlog) == 0);
		EXPECT(captured == 0 && backlog && ep.releases == 5 && fifo.size() == 500);
		std::vector<float> rendered;
		for (int guard = 0; guard < 10 && (backlog || rendered.empty()); ++guard)
		{
			captured = 0;
			EXPECT(pumpCapture(ep, fifo, out, captured, 480, 200, kSilent, [](unsigned, unsigned long) {}, backlog) == 0);
			rendered.insert(rendered.end(), out, out + captured * 2);
		}
		bool ordered = rendered.size() == 500 * 2;
		for (unsigned f = 0; ordered && f < 500; ++f) ordered = rendered[f * 2] == static_cast<float>(f);
		EXPECT(ordered);
	}
	// Render space smaller than frame capacity bounds the take, and frames already captured count against it.
	{
		FakeEndpoint ep; unsigned counter = 0;
		ep.addPacket(300, counter);
		FrameFifo fifo; fifo.configure(2, 4800);
		float out[600 * 2];
		bool backlog = false;
		unsigned captured = 100;
		EXPECT(pumpCapture(ep, fifo, out, captured, 480, 250, kSilent, [](unsigned, unsigned long) {}, backlog) == 0);
		EXPECT(captured == 250 && backlog && fifo.size() == 150); // 150 more fit (250 - 100), 150 wait
	}
	// A full FIFO counts the loss. It is never a hard error.
	{
		FakeEndpoint ep; unsigned counter = 0;
		ep.addPacket(500, counter); ep.addPacket(500, counter);
		FrameFifo fifo; fifo.configure(2, 600);
		float out[600 * 2];
		bool backlog = false;
		unsigned captured = 0;
		EXPECT(pumpCapture(ep, fifo, out, captured, 480, 0, kSilent, [](unsigned, unsigned long) {}, backlog) == 0);
		EXPECT(fifo.size() == 600 && fifo.dropped() == 400);
		EXPECT(ep.releases == 2);
	}
	// Silent packets become zeros, and the packet callback sees every packet.
	{
		FakeEndpoint ep; unsigned counter = 7;
		ep.addPacket(10, counter, kSilent);
		FrameFifo fifo; fifo.configure(2, 100);
		float out[20];
		bool backlog = false;
		unsigned captured = 0, seen = 0;
		EXPECT(pumpCapture(ep, fifo, out, captured, 100, 100, kSilent, [&](unsigned frames, unsigned long) { seen += frames; }, backlog) == 0);
		bool zeros = captured == 10;
		for (unsigned i = 0; i < 20; ++i) zeros = zeros && out[i] == 0.0f;
		EXPECT(zeros && seen == 10);
	}
	// A failing endpoint read is reported, not swallowed.
	{
		FakeEndpoint ep; unsigned counter = 0;
		ep.addPacket(10, counter);
		ep.failGetBuffer = -5;
		FrameFifo fifo; fifo.configure(2, 100);
		float out[20];
		bool backlog = false;
		unsigned captured = 0;
		EXPECT(pumpCapture(ep, fifo, out, captured, 100, 100, kSilent, [](unsigned, unsigned long) {}, backlog) == -5);
	}
	// Finding 3: a 2-channel to 6-channel change between reads is rejected; float is required.
	{
		WAVEFORMATEX a{}, b{};
		a.wFormatTag = b.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
		a.nChannels = 2; b.nChannels = 6;
		a.nSamplesPerSec = b.nSamplesPerSec = 48000;
		a.wBitsPerSample = b.wBitsPerSample = 32;
		a.nBlockAlign = 8; b.nBlockAlign = 24;
		EXPECT(!sameFrameLayout(a, b) && sameFrameLayout(a, a));
		EXPECT(isFloatMixFormat(&a) && !isFloatMixFormat(nullptr));
		WAVEFORMATEX pcm = a; pcm.wFormatTag = WAVE_FORMAT_PCM; pcm.wBitsPerSample = 16;
		EXPECT(!isFloatMixFormat(&pcm));
		WAVEFORMATEXTENSIBLE ext{};
		ext.Format = a; ext.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; ext.Format.cbSize = 22;
		ext.SubFormat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
		EXPECT(isFloatMixFormat(&ext.Format));
		ext.SubFormat.Data1 = 1; // PCM subtype
		EXPECT(!isFloatMixFormat(&ext.Format));
	}
	// Finding 4: a notice that arrives while the worker runs or after it failed, before the owner polls, allows recovery.
	{
		DeviceChangeGate gate;
		gate.beginAttempt();
		std::thread([&] { for (int i = 0; i < 1000; ++i) gate.notify(); }).join(); // other thread, before the owner polls
		gate.pauseAfterAttempt();
		EXPECT(gate.retryAllowed());
		DeviceChangeGate quiet;
		quiet.beginAttempt();
		quiet.pauseAfterAttempt();
		EXPECT(!quiet.retryAllowed());
		quiet.notify();
		EXPECT(quiet.retryAllowed());
		// A newer attempt moves the mark: an old notice does not allow a retry of the new failure.
		DeviceChangeGate next;
		next.notify();
		next.beginAttempt();
		next.pauseAfterAttempt();
		EXPECT(!next.retryAllowed());
		static_assert(sizeof(DeviceChangeGate().generation()) == 8, "the generation counter is 64 bits");
	}
	// Finding 5: the start is one transaction. Order is checked on success and on every injected failure.
	{
		FakeLifecycle ok;
		EXPECT(startOwner(ok) == 0);
		EXPECT(sameLog(ok, {"comInit", "reinit", "createEnumerator", "registerCallback", "markOwner"}));
		FakeLifecycle noEnum; noEnum.failAt = 2;
		EXPECT(startOwner(noEnum) == 12);
		EXPECT(sameLog(noEnum, {"comInit", "reinit", "createEnumerator", "releaseObjects", "comUninit"}));
		FakeLifecycle noReg; noReg.failAt = 3;
		EXPECT(startOwner(noReg) == 13);
		EXPECT(sameLog(noReg, {"comInit", "reinit", "createEnumerator", "registerCallback", "releaseEnumerator", "releaseObjects", "comUninit"}));
		FakeLifecycle noReinit; noReinit.failAt = 1;
		EXPECT(startOwner(noReinit) == 11);
		EXPECT(sameLog(noReinit, {"comInit", "reinit", "releaseObjects", "comUninit"}));
		FakeLifecycle noCom; noCom.comOwed = false; noCom.failAt = 3;
		EXPECT(startOwner(noCom) == 13);
		EXPECT(sameLog(noCom, {"comInit", "reinit", "createEnumerator", "registerCallback", "releaseEnumerator", "releaseObjects"}));
	}
	// Finding 5: the teardown runs on the owner thread only, in the order unregister, release, uninitialize.
	{
		FakeLifecycle owner;
		EXPECT(teardownOnOwner(owner));
		EXPECT(sameLog(owner, {"onOwnerThread", "releaseObjects", "unregister", "releaseEnumerator", "uninitialize"}));
		FakeLifecycle other; other.onOwner = false;
		EXPECT(!teardownOnOwner(other));
		EXPECT(sameLog(other, {"onOwnerThread"})); // nothing else is touched off the owner thread
		EXPECT(comOwnerMatches(0, 5) && comOwnerMatches(5, 5) && !comOwnerMatches(5, 6));
	}
	std::printf(failures ? "FAILED %d\n" : "ezsb2 audio operations PASS\n", failures);
	return failures ? 1 : 0;
}
