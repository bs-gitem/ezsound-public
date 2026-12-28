// Offline fixture for EZS-081 engine repairs 1, 3 and 4. test_eq_engine_repairs.py inserts the REAL engine code
// at the INSERT_ marks. Every endpoint is a fake: no device, no registry. The only files are a journal in %TEMP%.
#include <windows.h>
#include <mmreg.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <map>

#include "ezCaptureFormatJournal.h"
#include "ezEndpointIdentity.h"
#include "ezStateJournal.h"

constexpr int OKAY = 0, NOT_OKAY = 1, IS_FALSE = 0;
constexpr int PT_MAX_GENERIC_STRLEN = 512;
constexpr int SND_DEVICES_RULES_NOT_POSSIBLE = -1, SND_DEVICES_SET_MASTER_VOLUME_FAILED = -2;
constexpr int SND_DEVICES_GET_MASTER_VOLUME_FAILED = -3, SND_DEVICES_SET_MUTE_FAILED = -4;
#define SND_DEVICES_SET_STATUS_AND_RETURN_OK(status) { cast_handle->function_status = status; return OKAY; }
#ifndef DEVICE_STATE_ACTIVE
#define DEVICE_STATE_ACTIVE 0x1
#define DEVICE_STATE_NOTPRESENT 0x4
#endif
static const HRESULT notFound = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);

struct FakeVolume
{
	float level = 1.0f;
	BOOL muted = FALSE;
	int writes = 0;
	float loudest = 0.0f;   // the highest level written
	bool failReads = false;
	HRESULT GetMasterVolumeLevelScalar(float* out) { *out = level; return failReads ? E_FAIL : S_OK; }
	HRESULT GetMute(BOOL* out) { *out = muted; return failReads ? E_FAIL : S_OK; }
	HRESULT SetMasterVolumeLevelScalar(float value, const GUID*)
	{ level = value; ++writes; if (value > loudest) loudest = value; return S_OK; }
	HRESULT SetMute(BOOL value, const GUID*) { muted = value; ++writes; return S_OK; }
};

struct FakeDevice
{
	DWORD state = DEVICE_STATE_ACTIVE;
	FakeVolume volume;
	HRESULT GetState(DWORD* out) { *out = state; return S_OK; }
	HRESULT Activate(int, int, void*, void** out)
	{ if (state != DEVICE_STATE_ACTIVE) return E_FAIL; *out = &volume; return S_OK; }
};

std::map<std::wstring, FakeDevice> devices;
struct FakeEnumerator
{
	HRESULT GetDevice(const wchar_t* id, FakeDevice** out)
	{
		const auto found = devices.find(id);
		if (found == devices.end()) return notFound;
		*out = &found->second;
		return S_OK;
	}
} enumeratorObject;

template<class T> struct FakePtr
{
	T* value = nullptr;
	T** GetAddressOf() { return &value; }
	T* operator->() const { return value; }
	explicit operator bool() const { return value != nullptr; }
};
HRESULT fakeCreate(FakeEnumerator** out) { *out = &enumeratorObject; return S_OK; }

struct Notify { GUID guidEventContext; };

struct sndDevicesHdlType
{
	std::atomic<bool> ignoreVolumeCallbacks{false};
	FakeVolume* pEndptVolCapture = nullptr;
	FakeVolume* pEndptVolPlayback = nullptr;
	GUID guidThisApplication{};
	int function_status = 0;
	int playbackDeviceNum = 0;
	wchar_t pwszID[1][PT_MAX_GENERIC_STRLEN]{};
	wchar_t savedPlaybackDeviceID[PT_MAX_GENERIC_STRLEN]{};
	float savedPlaybackVolume = 0.0f;
	BOOL savedPlaybackMute = FALSE;
	BOOL playbackSettingsAreSaved = FALSE;
	std::mutex playbackSettingsMutex;
	wchar_t attachedPlaybackDeviceID[PT_MAX_GENERIC_STRLEN]{};
	GUID attachedEngine{};
};

// The recovery record lives in memory here; the engine keeps it in the registry.
using PlaybackSnapshot = ez::state::PlaybackSnapshot<PT_MAX_GENERIC_STRLEN>;
PlaybackSnapshot disk{};
bool onDisk = false;
LSTATUS savePlaybackSnapshot(const PlaybackSnapshot& s) { disk = s; onDisk = true; return ERROR_SUCCESS; }
LSTATUS readPlaybackSnapshot(PlaybackSnapshot& s)
{ if (!onDisk) return ERROR_FILE_NOT_FOUND; s = disk; return ERROR_SUCCESS; }
LSTATUS clearPlaybackSnapshot() { onDisk = false; return ERROR_SUCCESS; }
namespace ez { namespace registry { inline bool missing(LSTATUS s) { return s == ERROR_FILE_NOT_FOUND; } }}

// INSERT_SNAPSHOT

sndDevicesHdlType* g_hdl = nullptr;
// INSERT_ATTACH_HELPERS

// One attach, in the order sndDevicesReInit() runs it: playback setup, level sync, then the success mark.
int attach(sndDevicesHdlType* cast_handle, const wchar_t* output, bool failBeforeSuccess = false)
{
	int status = 0;
	int* ip_status = &status;
	int enabled = 1;
	int* ipDfxDeviceEnabledFlag = &enabled;
	float captureVolSetting = 0.0f;
	BOOL captureMuteState = FALSE;
	HRESULT hr = S_OK;

	cast_handle->ignoreVolumeCallbacks = true;
	if (!cast_handle->playbackSettingsAreSaved && FAILED(sndDevicesRestorePlaybackSettings(cast_handle)))
		return NOT_OKAY;
	wcscpy_s(cast_handle->pwszID[0], output);
	cast_handle->pEndptVolPlayback = &devices[output].volume;
	{
		// INSERT_SELECT
	}
	cast_handle->pEndptVolCapture->GetMute(&captureMuteState);
	// INSERT_SYNC
	if (failBeforeSuccess) return NOT_OKAY;
	rememberAttach(cast_handle);
	cast_handle->ignoreVolumeCallbacks = false;
	return enabled ? OKAY : NOT_OKAY;
}

// INSERT_CALLBACKS

HRESULT powerOff(sndDevicesHdlType* h)
{
	h->ignoreVolumeCallbacks = true;
	return sndDevicesRestorePlaybackSettings(h);
}

// INSERT_JOURNAL_HEAD

static int failures = 0;
#define EXPECT(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
static bool near_(float a, float b) { return a > b - 0.001f && a < b + 0.001f; }

static FakeVolume fxsound;
static void reset()
{
	devices.clear();
	fxsound = FakeVolume{};
	onDisk = false;
	disk = PlaybackSnapshot{};
}
static void newEngine(sndDevicesHdlType& h, unsigned long life)
{
	h.guidThisApplication.Data1 = life;
	h.pEndptVolCapture = &fxsound;
	h.playbackSettingsAreSaved = FALSE;
	h.savedPlaybackDeviceID[0] = L'\0';
	g_hdl = &h;
}
static void userSets(FakeVolume& control, float level, BOOL mute, bool onCapture)
{
	control.level = level;
	control.muted = mute;
	Notify change{};
	EXPECT(SUCCEEDED(onCapture ? captureNotify(&change) : playbackNotify(&change)));
}

// Speakers at 20% muted, FxSound at 100%: nothing gets louder, and the speakers are not written.
static void firstAttach()
{
	reset();
	sndDevicesHdlType h;
	newEngine(h, 1);
	auto& speakers = devices[L"speakers"].volume;
	speakers.level = 0.2f;
	speakers.muted = TRUE;
	EXPECT(attach(&h, L"speakers", true) == NOT_OKAY);   // a failed first try
	fxsound.level = 1.0f;
	fxsound.muted = FALSE;
	EXPECT(attach(&h, L"speakers") == OKAY);             // still counts as the first
	EXPECT(speakers.writes == 0);
	EXPECT(near_(fxsound.level, 0.2f) && fxsound.muted);
	// A second engine in the same process is a new first attach.
	EXPECT(SUCCEEDED(powerOff(&h)));
	newEngine(h, 2);
	speakers.level = 0.3f;
	fxsound.level = 1.0f;
	speakers.writes = 0;
	speakers.loudest = 0.0f;
	EXPECT(attach(&h, L"speakers") == OKAY);
	EXPECT(near_(speakers.level, 0.3f) && speakers.loudest <= 0.301f && near_(fxsound.level, 0.3f));
}

// The user sets 5% during play on the FxSound endpoint: power off keeps 5%.
static void userLevelSurvivesPowerOff()
{
	reset();
	sndDevicesHdlType h;
	newEngine(h, 3);
	auto& speakers = devices[L"speakers"].volume;
	speakers.level = 0.2f;
	EXPECT(attach(&h, L"speakers") == OKAY);
	userSets(fxsound, 0.05f, FALSE, true);
	EXPECT(near_(speakers.level, 0.05f));
	// The same output again changes nothing on it.
	speakers.writes = 0;
	EXPECT(attach(&h, L"speakers") == OKAY);
	EXPECT(speakers.writes == 0);
	EXPECT(SUCCEEDED(powerOff(&h)));
	EXPECT(near_(speakers.level, 0.05f) && !speakers.muted && !onDisk);
}

// A change to an output at 100% carries the level in use. A level set during the change belongs to no record.
static void changeOfOutput()
{
	reset();
	sndDevicesHdlType h;
	newEngine(h, 4);
	auto& speakers = devices[L"speakers"].volume;
	auto& loud = devices[L"loud"].volume;
	speakers.level = 0.2f;
	EXPECT(attach(&h, L"speakers") == OKAY);
	EXPECT(attach(&h, L"loud") == OKAY);
	EXPECT(near_(loud.level, 0.2f));
	EXPECT(near_(speakers.level, 0.2f));
	userSets(fxsound, 0.1f, FALSE, true);
	EXPECT(onDisk && std::wstring(disk.endpoint) == L"loud" && near_(disk.volume, 0.1f));
	userSets(loud, 0.15f, FALSE, false);
	EXPECT(near_(disk.volume, 0.15f) && near_(fxsound.level, 0.15f));
	// A failed change writes the record of the new output; a later level change must not move into it.
	devices[L"third"].volume.level = 0.9f;
	EXPECT(attach(&h, L"third", true) == NOT_OKAY);
	h.ignoreVolumeCallbacks = false;
	userSets(fxsound, 0.5f, FALSE, true);
	EXPECT(std::wstring(disk.endpoint) == L"third" && near_(disk.volume, 0.9f));
}

// The saved output is gone or unplugged: the start is not blocked and nothing is written to it.
static void removedOutput(DWORD state, bool erase)
{
	reset();
	sndDevicesHdlType h;
	newEngine(h, 5);
	devices[L"gone"].volume.level = 0.4f;
	devices[L"speakers"].volume.level = 0.2f;
	EXPECT(attach(&h, L"gone") == OKAY);
	const int writes = devices[L"gone"].volume.writes;
	if (erase) devices.erase(L"gone");
	else devices[L"gone"].state = state;
	EXPECT(attach(&h, L"speakers") == OKAY);
	EXPECT(std::wstring(disk.endpoint) == L"speakers");
	if (!erase) EXPECT(devices[L"gone"].volume.writes == writes);
	// The next engine start with the record of a removed output also goes on.
	wcscpy_s(disk.endpoint, L"gone");
	onDisk = true;
	newEngine(h, 6);
	EXPECT(attach(&h, L"speakers") == OKAY);
}

// Letting go of an output never makes it louder.
static void restoreNeverLouder()
{
	// Speakers at 20%, a change to an output at 100%, power off.
	reset();
	sndDevicesHdlType h;
	newEngine(h, 7);
	auto& speakers = devices[L"speakers"].volume;
	auto& loud = devices[L"loud"].volume;
	speakers.level = 0.2f;
	EXPECT(attach(&h, L"speakers") == OKAY);
	EXPECT(attach(&h, L"loud") == OKAY);
	EXPECT(SUCCEEDED(powerOff(&h)));
	EXPECT(near_(loud.level, 0.2f) && near_(speakers.level, 0.2f) && !onDisk);

	// A record of 80% left after a kill, the user now at 30%, a new engine start.
	reset();
	auto& out = devices[L"speakers"].volume;
	out.level = 0.3f;
	wcscpy_s(disk.endpoint, L"speakers");
	disk.volume = 0.8f;
	disk.muted = 0;
	onDisk = true;
	newEngine(h, 8);
	EXPECT(attach(&h, L"speakers") == OKAY);
	EXPECT(near_(out.level, 0.3f) && out.loudest <= 0.301f);

	// Muted now, record not muted: stays muted.
	out.muted = TRUE;
	EXPECT(SUCCEEDED(powerOff(&h)));
	EXPECT(out.muted && !onDisk);

	// Present level above the record: the record wins.
	out.muted = FALSE;
	newEngine(h, 9);
	EXPECT(attach(&h, L"speakers") == OKAY);
	out.level = 0.6f;
	EXPECT(SUCCEEDED(powerOff(&h)));
	EXPECT(near_(out.level, 0.3f) && !out.muted && !onDisk);

	// A failed read is a failed restore: nothing is written and the record stays.
	newEngine(h, 10);
	EXPECT(attach(&h, L"speakers") == OKAY);
	out.failReads = true;
	out.writes = 0;
	EXPECT(FAILED(powerOff(&h)));
	EXPECT(out.writes == 0 && onDisk);
}

// A journal for a capture id that no longer exists is deleted. A present, unverified one stays.
static void oldCaptureJournal()
{
	reset();
	wchar_t temp[MAX_PATH]{};
	GetTempPathW(MAX_PATH, temp);
	const std::wstring directory = std::wstring(temp) + L"ez-eq-repairs-" + std::to_wstring(GetCurrentProcessId());
	const ez::capture::Journal journal(directory);
	const auto file = directory + L"\\capture-format.restore";
	const auto write = [&](const wchar_t* id) {
		ez::capture::Record record{};
		wcscpy_s(record.endpoint, id);
		for (auto* format : {&record.format, &record.previous, &record.target})
		{
			format->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
			format->Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
		}
		HANDLE lock = nullptr;
		EXPECT(journal.acquire(lock, true) == S_OK);
		EXPECT(journal.save(record) == S_OK);
		CloseHandle(lock);
	};
	const auto exists = [&] { return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES; };

	write(L"old-id");
	EXPECT(journal.recover(applyHead) == S_OK && !exists());

	devices[L"removed"].state = DEVICE_STATE_NOTPRESENT;
	write(L"removed");
	EXPECT(journal.recover(applyHead) == S_OK && !exists());

	devices[L"present"];
	write(L"present");
	EXPECT(journal.recover(applyHead) == notFound && exists());

	DeleteFileW(file.c_str());
	DeleteFileW((file + L".lock").c_str());
	RemoveDirectoryW(directory.c_str());
}

int main()
{
	firstAttach();
	userLevelSurvivesPowerOff();
	changeOfOutput();
	removedOutput(DEVICE_STATE_NOTPRESENT, false);
	removedOutput(0x8 /* unplugged */, false);
	removedOutput(0, true);
	restoreNeverLouder();
	oldCaptureJournal();
	std::printf("eq engine repairs %s (%d)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
