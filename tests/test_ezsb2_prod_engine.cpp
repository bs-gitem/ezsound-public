// B6 step 5, fixture A: runs the REAL sndDevicesInit.cpp, sndDevicesDoCapture.cpp and AudioPassthruPrivate.cpp.
// Fakes replace only the Windows objects (see test_ezsb2_prod_fakes.h). Mutants x13, x14, x15, m04, m08 go red here.
// sndDevicesRestoreDefaultDevice is a stub: the real one reads and restores a saved playback snapshot from the
// real registry and a real endpoint, and a test must never do that.
#include "test_ezsb2_prod_fakes.h"
#include "u_AudioPassthru.h"
#include "sndDevices.h"
#include "operatingSystem.h"
#include <thread>
#include <cassert>

// ---- stubs for code that lives in files this fixture does not compile ------------------------------------------
static sndDevicesHdlType* g_handle = nullptr;
static int g_reinitCalls = 0, g_reinitResult = OKAY, g_numRealDevices = 0, g_restoreCalls = 0;
static bool g_noticeDuringReinit = false;

int sndDevicesReInit(PT_HANDLE* hp, int, int* numRealDevices, int* dfxEnabled, int* status)
{
	g_handle = reinterpret_cast<sndDevicesHdlType*>(hp);
	++g_reinitCalls;
	if (g_noticeDuringReinit && g_handle) g_handle->deviceChangeGate.notify();   // the OS callback arrives mid-attempt
	g_noticeDuringReinit = false;
	*numRealDevices = g_numRealDevices;
	*dfxEnabled = IS_FALSE;
	*status = SND_DEVICES_DEVICE_OPERATION_COMPLETED;
	return g_reinitResult;
}
int sndDevicesRestoreDefaultDevice(PT_HANDLE* hp, int* flag)
{
	++g_restoreCalls;
	auto* h = reinterpret_cast<sndDevicesHdlType*>(hp);
	if (h) h->captureFormatLock = nullptr;
	*flag = SND_DEVICES_DEVICE_OPERATION_COMPLETED;
	return OKAY;
}
HRESULT sndDevicesRecoverCaptureFormat() { return S_OK; }
HRESULT sndDevicesUpdatePlaybackSnapshot(sndDevicesHdlType*, float, BOOL) { return S_OK; }
int operatingSystemGetSystemProperties(unsigned int* info, int* cores) { *info = 0; *cores = 1; return OKAY; }
int sndCheckDeviceChanges(PT_HANDLE*, BOOL*) { return OKAY; }
int sndDevices_GetAll(PT_HANDLE*, int*) { return OKAY; }
int sndDevicesGetID(PT_HANDLE*, int, wchar_t*, int*) { return NOT_OKAY; }
int sndDevicesGetPlaybackDeviceAvialblility(PT_HANDLE*, BOOL* ok) { *ok = TRUE; return OKAY; }
int sndDevicesSetBufferSizeMilliSecs(PT_HANDLE*, int) { return OKAY; }
int sndDevicesDoPlayback(PT_HANDLE*, int*) { return OKAY; }
int sndDevicesWriteToRegistry(PT_HANDLE*, int, wchar_t*, wchar_t*) { return NOT_OKAY; }
int sndDeviceReadFromRegistry(PT_HANDLE*, int, wchar_t*, wchar_t*) { return NOT_OKAY; }
int DfxDsp::setSignalFormat(int, int, int, int) { return OKAY; }
int DfxDsp::processAudio(short*, short*, int, int) { return OKAY; }
#include "test_ezsb2_prod_mmstubs.h"

// ---- the enumerator seam ----------------------------------------------------------------------------------------
static FakeEnumerator* g_enumerator = nullptr;
static long g_createResult = S_OK;
static int g_createCalls = 0;
static long fakeCreate(const GUID&, const GUID&, void** out)
{
	++g_createCalls;
	if (g_createResult < 0) { *out = nullptr; return g_createResult; }
	*out = static_cast<IMMDeviceEnumerator*>(g_enumerator);
	g_enumerator->AddRef();
	return S_OK;
}

// COM count of this thread: a fresh CoInitialize returns S_OK only when no earlier call is still owed.
static bool comBalanced()
{
	const HRESULT hr = CoInitialize(nullptr);
	if (SUCCEEDED(hr)) CoUninitialize();
	return hr == S_OK;
}

static int initHandle(sndDevicesHdlType* h)
{
	int status = 0;
	return sndDevicesInit(reinterpret_cast<PT_HANDLE*>(h), nullptr, SND_DEVICES_INIT_FOR_PROCESSING, 0, &status);
}

// x13 and x14: the production start and teardown adapters in sndDevicesInit.cpp.
static void testInitAndTeardown()
{
	ez::audio::systemCalls().createEnumerator = &fakeCreate;
	FakeEnumerator enumerator;
	g_enumerator = &enumerator;
	EXPECT(comBalanced());

	// A failed reinit rolls back the CoInitialize it made (x14 skips the rollback uninitialize).
	{
		auto* h = new sndDevicesHdlType{};
		g_reinitResult = NOT_OKAY_NO_BREAK; g_reinitCalls = 0; g_createCalls = 0;
		EXPECT(initHandle(h) == NOT_OKAY_NO_BREAK);
		EXPECT(g_reinitCalls == 1 && g_createCalls == 0 && enumerator.registers == 0);
		EXPECT(h->comOwnerThreadId == 0);
		EXPECT(comBalanced());
	}
	// A failed enumerator creation rolls back too, and registers nothing.
	{
		auto* h = new sndDevicesHdlType{};
		g_reinitResult = OKAY; g_createResult = REGDB_E_CLASSNOTREG; g_reinitCalls = 0; g_createCalls = 0;
		EXPECT(initHandle(h) == NOT_OKAY_NO_BREAK);
		EXPECT(g_createCalls == 1 && enumerator.registers == 0 && h->pNotifyEnumerator == nullptr);
		EXPECT(comBalanced());
		g_createResult = S_OK;
	}
	// A good start registers once, keeps the enumerator and marks this thread as the owner.
	{
		auto* h = new sndDevicesHdlType{};
		g_reinitResult = OKAY; g_reinitCalls = 0;
		EXPECT(initHandle(h) == OKAY);
		EXPECT(enumerator.registers == 1 && enumerator.registered == &h->DeviceEvents);
		EXPECT(h->pNotifyEnumerator == &enumerator && h->comOwnerThreadId == GetCurrentThreadId());
		// Teardown on another thread touches nothing.
		std::thread other([&] { sndDevicesFree(reinterpret_cast<PT_HANDLE*>(h)); });
		other.join();
		EXPECT(enumerator.unregisters == 0 && h->pNotifyEnumerator == &enumerator);
		// Teardown on the owner thread unregisters once, releases the enumerator and balances COM (x13 skips the unregister).
		const long before = enumerator.releases;
		EXPECT(sndDevicesFree(reinterpret_cast<PT_HANDLE*>(h)) == OKAY);
		EXPECT(enumerator.unregisters == 1);
		EXPECT(enumerator.releases > before && h->pNotifyEnumerator == nullptr && h->comOwnerThreadId == 0);
		EXPECT(comBalanced());
	}
	ez::audio::systemCalls() = ez::audio::SystemCalls{};
}

// m04: a packet larger than the heap buffer leaves a backlog. The production loop must leave at once,
// with one padding read and the rest of the packet kept in the FIFO.
static void testCaptureBacklog()
{
	auto* h = new sndDevicesHdlType{};
	FakeClient capture, playback;
	FakeLoopback loop;
	loop.addPacket(1000);
	playback.padding = 100; playback.bufferFrames = 1152;
	capture.bufferFrames = 1152;
	h->pAudioClientCapture = &capture;
	h->pAudioClientPlayback = &playback;
	h->pAudioCaptureLoopback = &loop;
	h->wfxCapture.nChannels = 2; h->wfxCapture.nSamplesPerSec = 48000;
	h->wfxPlayback.nChannels = 2; h->wfxPlayback.nSamplesPerSec = 48000;
	h->captureBufAllocSize = 800;       // 400 frames
	h->playbackBufAllocSize = 2400;
	h->bufferFrameSizeCapture = 1152; h->bufferFrameSizePlayback = 1152;
	h->upsampleRatio = 1;
	std::vector<float> captureBuf(800), playbackBuf(2400);
	h->fCaptureBuf = captureBuf.data(); h->fPlaybackBuf = playbackBuf.data();
	h->captureReady = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	h->playbackReady = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	h->stopAudioCaptureAndPlaybackLoop = 0;
	// Public sizes the queue before the worker starts, as prepareWorker() does. The loop never allocates.
	h->captureFifo.configure(2, ez::audio::fifoCapacity(48000, ez::audio::frameCapacity(*h)));
	float* buffer = nullptr; int sets = 0, flag = -99; WAVEFORMATEX* format = nullptr;
	EXPECT(sndDevicesDoCapture(reinterpret_cast<PT_HANDLE*>(h), &buffer, &sets, &format, &flag) == OKAY);
	EXPECT(flag == SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS);
	EXPECT(sets == 400);                         // one heap buffer of frames, not the whole packet
	EXPECT(h->captureFifo.size() == 600);        // the rest of the packet waits for the next call
	EXPECT(loop.released == 1);                  // the endpoint buffer went back at once
	EXPECT(playback.paddingCalls == 1);          // m04 reads padding a second time because it does not leave on backlog
	CloseHandle(h->captureReady); CloseHandle(h->playbackReady);
}

// m08 and x15: AudioPassthruPrivate. The start goes through the production init(). The fake enumerator is the seam.
static void testRetryAndOwnerTeardown()
{
	FakeEnumerator enumerator;
	g_enumerator = &enumerator;
	ez::audio::systemCalls().createEnumerator = &fakeCreate;
	g_reinitResult = OKAY; g_numRealDevices = 0; g_createResult = S_OK;

	// m08: a device notice that arrives during a failed attempt must still allow the next retry.
	{
		AudioPassthruPrivate engine;
		EXPECT(engine.init() == OKAY);
		g_reinitCalls = 0; g_noticeDuringReinit = true;
		engine.processTimer();                       // attempt 1: the notice lands inside it, no device, retry pauses
		EXPECT(g_reinitCalls == 1);
		engine.processTimer();                       // the pause is lifted: the notice is newer than the attempt start
		engine.processTimer();                       // attempt 2
		EXPECT(g_reinitCalls == 2);                  // m08 re-marks the attempt when it pauses, so the retry never comes
		engine.processTimer();                       // attempt 2 had no notice: it stays paused
		engine.processTimer();
		engine.processTimer();
		EXPECT(g_reinitCalls == 2);
	}
	// x15: destroying the engine on a thread that does not own the COM count must touch nothing.
	{
		auto* engine = new AudioPassthruPrivate;
		EXPECT(engine->init() == OKAY);
		EXPECT(g_handle != nullptr && g_handle->comOwnerThreadId == GetCurrentThreadId());
		const HANDLE lock = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		g_handle->captureFormatLock = lock;
		g_restoreCalls = 0;
		const int unregistersBefore = enumerator.unregisters;
		std::thread other([&] { delete engine; });
		other.join();
		DWORD flags = 0;
		EXPECT(g_restoreCalls == 0);                 // x15 restores the default device from the wrong thread
		EXPECT(g_handle->captureFormatLock == lock && GetHandleInformation(lock, &flags));
		EXPECT(enumerator.unregisters == unregistersBefore);
		// Control: the owner thread tears everything down.
		auto* second = new AudioPassthruPrivate;
		EXPECT(second->init() == OKAY);
		g_handle->captureFormatLock = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		g_restoreCalls = 0;
		const int before = enumerator.unregisters;
		delete second;
		EXPECT(g_restoreCalls == 1 && g_handle->captureFormatLock == nullptr);
		EXPECT(enumerator.unregisters == before + 1);
		CloseHandle(lock);
	}
	ez::audio::systemCalls() = ez::audio::SystemCalls{};
}

int main()
{
	makeNonInteractive();
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	if (std::getenv("EZ_PLANT_ASSERT")) assert(!"planted fault");
	testInitAndTeardown();
	testCaptureBacklog();
	testRetryAndOwnerTeardown();
	if (failures) { std::printf("ezsb2 production engine FAIL (%d)\n", failures); return 1; }
	std::printf("ezsb2 production engine PASS\n");
	return 0;
}
