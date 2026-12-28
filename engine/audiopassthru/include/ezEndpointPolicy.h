/*
EZ Sound
This file is part of EZ Sound, a fork of FxSound (AGPL-3.0). See LICENSE.
*/
#pragma once
#include "ezEndpointIdentity.h"

// EZ Sound output endpoint policy.
//
// FxSound selects its output by making that device the Windows default device.
// That fails when another program owns the Windows default:
//   - BEACN keeps the default on its "System" channel.
//   - BEACN "Assignments" sets a per-app output rule. Windows then tells the
//     assigned app that its default device is, for example, "Game".
// The engine then played its processed sound into a BEACN channel. BEACN sent it
// back to the engine input. Result: a feedback loop and a silent TV (2026-12-04).
//
// EZ Sound rules:
//   1. Open the output endpoint by its id. Never change the Windows default.
//   2. Never play into an endpoint that returns the sound to the engine input.
//   3. Never guess. If no stored choice is usable, select no output and report it.
//
// Synthetic IDs in the policy self-check use the compatibility selector.
namespace ez { namespace endpoint {

constexpr const wchar_t* kMixerEndpointSuffix = L"(BEACN Mix Create)";
constexpr const wchar_t* kEngineEndpointName = L"FxSound Audio Enhancer";

// True if sound sent to this endpoint comes back into the engine input.
//   - The engine's own capture endpoint (FxSound Speakers).
//   - Every BEACN Mix Create channel: BEACN mixes it into the listening device,
//     and the listening device is the engine's capture endpoint.
inline bool formsLoop(const wchar_t* friendlyName, bool isEngineCaptureEndpoint)
{
	if (isEngineCaptureEndpoint)
		return true;
	return friendlyName != nullptr &&
	       (wcsstr(friendlyName, kMixerEndpointSuffix) != nullptr ||
	        wcsstr(friendlyName, kEngineEndpointName) != nullptr);
}

struct Candidate
{
	const wchar_t* id;
	const wchar_t* friendlyName;
	bool active;                  // Windows reports DEVICE_STATE_ACTIVE
	bool isEngineCaptureEndpoint; // the FxSound virtual device
	bool supportsPlayback = true; // resolved mix format has at least two channels
	Driver driver = Driver::legacyDisplayName;
};

enum class Reason { userSelected, none };

struct Choice
{
	int index;     // index into the candidate list, or -1
	Reason reason;
};

inline bool formsLoop(const Candidate& c)
{
	const auto driver = c.driver == Driver::legacyDisplayName ? routeDriver(c.id) : c.driver;
	if (driver == Driver::legacyDisplayName)
		return formsLoop(c.friendlyName, c.isEngineCaptureEndpoint);
	return driver != Driver::other || (c.driver != Driver::legacyDisplayName && c.isEngineCaptureEndpoint);
}

inline bool usable(const Candidate& c)
{
	return c.id != nullptr && c.id[0] != L'\0' && c.active && c.supportsPlayback &&
	       !formsLoop(c);
}

inline int findUsable(const Candidate* list, int count, const wchar_t* id)
{
	if (id == nullptr || id[0] == L'\0')
		return -1;
	for (int i = 0; i < count; i++)
		if (usable(list[i]) && wcscmp(list[i].id, id) == 0)
			return i;
	return -1;
}

// The saved endpoint ID is authoritative. The last two arguments preserve the
// selector's original signature for callers with historic route metadata.
inline Choice choose(const Candidate* list, int count,
                     const wchar_t* userSelectedId,
                     const wchar_t* /*mostRecentId*/,
                     const wchar_t* /*windowsDefaultId*/)
{
	const int index = findUsable(list, count, userSelectedId);
	return { index, index >= 0 ? Reason::userSelected : Reason::none };
}

inline const wchar_t* refusalText(const wchar_t* id, const Candidate* candidate)
{
	if (id == nullptr || id[0] == L'\0')
		return L"Choose a playback output in EZ Sound.";
	if (candidate == nullptr)
		return L"The selected playback output is missing.";
	if (formsLoop(*candidate))
		return L"The selected output returns audio to the EZ Sound input.";
	if (!candidate->active)
		return L"The selected playback output is inactive.";
	if (!candidate->supportsPlayback)
		return L"The selected playback output has no supported stereo mix format.";
	return nullptr;
}

inline const wchar_t* reasonText(Reason r)
{
	switch (r)
	{
	case Reason::userSelected:   return L"user selected";
	default:                     return L"no usable output";
	}
}

}}
