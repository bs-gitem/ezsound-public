// Shared fakes for the production-path fixtures (B6 step 5). The fixtures compile the REAL production files
// (sndDevicesInit.cpp, sndDevicesDoCapture.cpp, sndDevicesSetupDevices.cpp, AudioPassthruPrivate.cpp) and drive
// their public entry points. Only the Windows objects are fake: a device enumerator, two audio clients and a
// loopback capture client. Nothing here opens a real device, the real registry or any Windows sound setting.
#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include <cstdlib>
#include <crtdbg.h>

// No fixture may open a window. Assertions, runtime errors and crashes print to stderr and end the process non-zero.
inline void makeNonInteractive()
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
	_set_error_mode(_OUT_TO_STDERR);
	for (int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
		_CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
	}
}

static int failures = 0;
#define EXPECT(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// IUnknown boilerplate. These fakes live as long as the test, so Release never deletes.
#define FAKE_UNKNOWN(IFACE) \
	ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; } \
	ULONG STDMETHODCALLTYPE Release() override { ++releases; return refs > 0 ? --refs : 0; } \
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override { \
		if (id == IID_IUnknown || id == __uuidof(IFACE)) { *out = static_cast<IFACE*>(this); AddRef(); return S_OK; } \
		*out = nullptr; return E_NOINTERFACE; } \
	long refs = 1, releases = 0;

// A device enumerator that records the notification registration.
struct FakeEnumerator : IMMDeviceEnumerator
{
	FAKE_UNKNOWN(IMMDeviceEnumerator)
	int registers = 0, unregisters = 0;
	IMMNotificationClient* registered = nullptr;
	HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow, DWORD, IMMDeviceCollection**) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow, ERole, IMMDevice**) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR, IMMDevice**) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient* client) override { ++registers; registered = client; return S_OK; }
	HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient* client) override
	{ if (client == registered) { ++unregisters; registered = nullptr; } return S_OK; }
};

// A loopback capture client. It hands out the queued packets one at a time and counts the releases.
struct FakeLoopback : IAudioCaptureClient
{
	FAKE_UNKNOWN(IAudioCaptureClient)
	std::vector<std::vector<float>> packets;   // interleaved stereo
	size_t next = 0, released = 0;
	void addPacket(unsigned frames)
	{
		packets.emplace_back(static_cast<size_t>(frames) * 2, 0.25f);
	}
	HRESULT STDMETHODCALLTYPE GetNextPacketSize(UINT32* frames) override
	{ *frames = next < packets.size() ? UINT32(packets[next].size() / 2) : 0; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** data, UINT32* frames, DWORD* flags, UINT64*, UINT64*) override
	{
		if (next >= packets.size()) return AUDCLNT_S_BUFFER_EMPTY;
		*data = reinterpret_cast<BYTE*>(packets[next].data());
		*frames = UINT32(packets[next].size() / 2);
		*flags = 0;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32) override { ++next; ++released; return S_OK; }
};

// An audio client with scripted answers and call counters.
struct FakeClient : IAudioClient
{
	FAKE_UNKNOWN(IAudioClient)
	int initializeCalls = 0, paddingCalls = 0, startCalls = 0, stopCalls = 0;
	DWORD lastFlags = 0;
	UINT32 padding = 0, bufferFrames = 1152;
	WAVEFORMATEXTENSIBLE mix{};
	IAudioCaptureClient* loopback = nullptr;
	HRESULT STDMETHODCALLTYPE Initialize(AUDCLNT_SHAREMODE, DWORD flags, REFERENCE_TIME, REFERENCE_TIME, const WAVEFORMATEX*, LPCGUID) override
	{ ++initializeCalls; lastFlags = flags; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32* frames) override { *frames = bufferFrames; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetStreamLatency(REFERENCE_TIME*) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32* value) override { ++paddingCalls; *value = padding; return S_OK; }
	HRESULT STDMETHODCALLTYPE IsFormatSupported(AUDCLNT_SHAREMODE, const WAVEFORMATEX*, WAVEFORMATEX**) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX** out) override
	{
		*out = static_cast<WAVEFORMATEX*>(CoTaskMemAlloc(sizeof(WAVEFORMATEXTENSIBLE)));
		std::memcpy(*out, &mix, sizeof(WAVEFORMATEXTENSIBLE));
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetDevicePeriod(REFERENCE_TIME*, REFERENCE_TIME*) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE Start() override { ++startCalls; return S_OK; }
	HRESULT STDMETHODCALLTYPE Stop() override { ++stopCalls; return S_OK; }
	HRESULT STDMETHODCALLTYPE Reset() override { return S_OK; }
	HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE GetService(REFIID id, void** out) override
	{
		if (id == __uuidof(IAudioCaptureClient) && loopback) { *out = loopback; return S_OK; }
		*out = nullptr;
		return E_NOINTERFACE;
	}
};

// 48 kHz stereo 32-bit float, the format the capture path accepts. `channels` lets a test change the layout.
inline WAVEFORMATEXTENSIBLE floatFormat(WORD channels = 2)
{
	WAVEFORMATEXTENSIBLE f{};
	f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
	f.Format.nChannels = channels;
	f.Format.nSamplesPerSec = 48000;
	f.Format.wBitsPerSample = 32;
	f.Format.nBlockAlign = WORD(channels * 4);
	f.Format.nAvgBytesPerSec = 48000u * f.Format.nBlockAlign;
	f.Format.cbSize = 22;
	f.Samples.wValidBitsPerSample = 32;
	f.SubFormat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
	return f;
}
