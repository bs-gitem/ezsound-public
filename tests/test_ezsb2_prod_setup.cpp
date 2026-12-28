// B6 step 5, fixture B: runs the REAL sndDevicesFinalSetupCaptureDevice from sndDevicesSetupDevices.cpp (mutant m06).
// Only FinalSetupCaptureDevice is called. The other functions in that file (restore, playback setup) touch the real
// registry and real endpoints, and this fixture never calls them.
#include "test_ezsb2_prod_fakes.h"
#include "u_AudioPassthru.h"
#include "sndDevices.h"
#include "operatingSystem.h"

// ---- stubs for code in files this fixture does not compile -------------------------------------------------------
#include "test_ezsb2_prod_mmstubs.h"
long sndDevicesRestoreCaptureFormat(sndDevicesHdlType*) { return S_OK; }   // restore path: never called here
int sndDevices_ReleaseAllAudioObjects(PT_HANDLE*) { return OKAY; }
int operatingSystemGetSystemProperties(unsigned int* info, int* cores) { *info = 0; *cores = 1; return OKAY; }

static void prepare(sndDevicesHdlType& h, FakeClient& client, WORD channels)
{
	h.numRealDevices = 1;
	h.pAudioClientCapture = &client;
	h.IID_IAudioCaptureClient = __uuidof(IAudioCaptureClient);
	const auto expected = floatFormat(2);
	std::memcpy(&h.wfxCapture, &expected.Format, sizeof(WAVEFORMATEX));
	client.mix = floatFormat(channels);
}

int main()
{
	makeNonInteractive();
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	CoInitialize(nullptr);
	FakeLoopback loop;
	{
		// m06: a mix format with a different channel layout must be refused BEFORE Initialize.
		auto* h = new sndDevicesHdlType{};
		FakeClient client;
		prepare(*h, client, 6);
		int status = 0;
		const int rc = sndDevicesFinalSetupCaptureDevice(reinterpret_cast<PT_HANDLE*>(h), &status);
		EXPECT(rc == OKAY);
		EXPECT(status == SND_DEVICES_DEVICE_INIT_PROP_FAILED);
		EXPECT(client.initializeCalls == 0);
	}
	{
		// Control: the matching float layout goes through Initialize once and reports success.
		auto* h = new sndDevicesHdlType{};
		FakeClient client;
		client.loopback = &loop;
		prepare(*h, client, 2);
		int status = -1;
		const int rc = sndDevicesFinalSetupCaptureDevice(reinterpret_cast<PT_HANDLE*>(h), &status);
		EXPECT(rc == OKAY);
		EXPECT(status == SND_DEVICES_DEVICE_OPERATION_COMPLETED);
		EXPECT(client.initializeCalls == 1);
		EXPECT(h->pAudioCaptureLoopback == &loop);
		if (h->captureReady) CloseHandle(h->captureReady);
	}
	CoUninitialize();
	if (failures) { std::printf("ezsb2 production setup FAIL (%d)\n", failures); return 1; }
	std::printf("ezsb2 production setup PASS\n");
	return 0;
}
