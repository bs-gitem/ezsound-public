/*
EZ Sound
This file is part of EZ Sound, a fork of FxSound (AGPL-3.0). See LICENSE.
*/
#pragma once
#include <cstdlib>
#include <string>
#include <wchar.h>

// EZ Sound keeps its engine state in its own per-user registry branch.
//
// The FxSound engine writes its state (last output device, EQ, effect values)
// below HKCU\SOFTWARE\DFX. BJSound and FxSound use the same engine and the same
// branch. Without this file a test of EZ Sound changes the output device of
// BJSound. Every engine registry call goes through the reg module, so the reg
// module is the one place that applies this mapping.
//
// Only the per-user branch moves. HKLM\SOFTWARE\DFX belongs to the audio driver
// installer (it holds the driver endpoint id) and EZ Sound only reads it.
namespace ez { namespace registry {

constexpr const wchar_t* kSharedRoot  = L"SOFTWARE\\DFX";
constexpr const wchar_t* kPrivateRoot = L"SOFTWARE\\EZSound";
constexpr const wchar_t* kTestRoot    = L"SOFTWARE\\EZSound\\SelfTest";
constexpr int kCurrentUserClass = 4; // REG_CURRENT_USER in reg.h

inline const wchar_t* currentUserRoot()
{
	// Cache the launch setting on first engine registry access. A nonempty
	// malformed redirect still isolates the registry.
	static const auto root = [] {
		size_t count = 0;
		_wgetenv_s(&count, nullptr, 0, L"EZSOUND_DATA_DIR");
		return count > 1 ? kTestRoot : kPrivateRoot;
	}();
	return root;
}

inline bool underRoot(const wchar_t* path, const wchar_t* root)
{
	const auto length = wcslen(root);
	return _wcsnicmp(path, root, length) == 0 &&
		(path[length] == L'\\' || path[length] == L'\0');
}

// Returns the path that EZ Sound must use for the given engine path.
inline std::wstring privatePath(int keyClass, const wchar_t* path)
{
	if (path == nullptr)
		return std::wstring();

	if (keyClass == kCurrentUserClass)
	{
		const auto root = currentUserRoot();
		if (underRoot(path, kSharedRoot))
			return std::wstring(root) + (path + wcslen(kSharedRoot));
		if (root == kTestRoot && !underRoot(path, kTestRoot) && underRoot(path, kPrivateRoot))
			return std::wstring(root) + (path + wcslen(kPrivateRoot));
	}

	return std::wstring(path);
}

// Mutation paths must stay inside the per-user EZ Sound branch.
inline std::wstring mutationPath(int keyClass, const wchar_t* path)
{
	if (keyClass != kCurrentUserClass || path == nullptr || *path == L'\0')
		return {};
	const auto mapped = privatePath(keyClass, path);
	const auto root = currentUserRoot();
	const auto rootLength = wcslen(root);
	if (!underRoot(mapped.c_str(), root))
		return {};
	for (size_t start = rootLength + 1; start <= mapped.size(); )
	{
		const auto separator = mapped.find(L'\\', start);
		const auto component = mapped.substr(start, separator == std::wstring::npos ? separator : separator - start);
		if (component.empty() || component == L"." || component == L"..")
			return {};
		if (separator == std::wstring::npos)
			break;
		start = separator + 1;
	}
	return mapped;
}

// Holds the mapped path for the length of one reg module call.
// A null path stays null, so the null checks of the caller still work.
class Remapped
{
public:
	wchar_t* apply(int keyClass, wchar_t* path)
	{
		if (path == nullptr)
			return nullptr;
		path_ = privatePath(keyClass, path);
		return &path_[0];
	}
private:
	std::wstring path_;
};

}}
