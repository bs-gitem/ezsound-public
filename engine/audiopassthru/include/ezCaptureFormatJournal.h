/*
EZ Sound
This file is part of EZ Sound, a fork of FxSound (AGPL-3.0). See LICENSE.
*/
#pragma once

#include <windows.h>
#include <mmreg.h>
#include <algorithm>
#include <cstddef>
#include <ks.h>
#include <ksmedia.h>
#include <iterator>
#include <string>
#include <utility>

namespace ez { namespace capture {

struct Record
{
	DWORD version = 2;
	wchar_t endpoint[512]{};
	WAVEFORMATEXTENSIBLE format{};
	WAVEFORMATEXTENSIBLE previous{};
	WAVEFORMATEXTENSIBLE target{};

	static bool validFormat(const WAVEFORMATEXTENSIBLE& value)
	{
		return value.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
			value.Format.cbSize == sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
	}

	static bool matches(const WAVEFORMATEXTENSIBLE& first, const WAVEFORMATEXTENSIBLE& second)
	{
		const auto& a = first.Format;
		const auto& b = second.Format;
		// Byte rate is derived from the frame size and sample rate for PCM/float.
		// Other subformats can use it as part of the format contract.
		constexpr GUID pcm{STATIC_KSDATAFORMAT_SUBTYPE_PCM};
		constexpr GUID ieeeFloat{STATIC_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT};
		const bool fixedRate = IsEqualGUID(first.SubFormat, pcm) ||
			IsEqualGUID(first.SubFormat, ieeeFloat);
		return validFormat(first) && validFormat(second) &&
			a.wFormatTag == b.wFormatTag && a.nChannels == b.nChannels &&
			a.nSamplesPerSec == b.nSamplesPerSec && a.nBlockAlign == b.nBlockAlign &&
			a.wBitsPerSample == b.wBitsPerSample &&
			first.Samples.wValidBitsPerSample == second.Samples.wValidBitsPerSample &&
			first.dwChannelMask == second.dwChannelMask &&
			IsEqualGUID(first.SubFormat, second.SubFormat) &&
			(fixedRate || a.nAvgBytesPerSec == b.nAvgBytesPerSec);
	}

	bool valid() const
	{
		return endpoint[0] != L'\0' &&
			std::find(std::begin(endpoint), std::end(endpoint), L'\0') != std::end(endpoint) &&
			validFormat(format) &&
			(version == 1 || (version == 2 && validFormat(previous) && validFormat(target)));
	}

	bool owns(const WAVEFORMATEXTENSIBLE& current) const
	{
		return version == 2 && (matches(previous, current) || matches(target, current));
	}
};

inline HRESULT lastError() { return HRESULT_FROM_WIN32(GetLastError()); }

inline std::wstring directory()
{
	const DWORD size = GetEnvironmentVariableW(L"APPDATA", nullptr, 0);
	std::wstring path(size, L'\0');
	const DWORD length = size ? GetEnvironmentVariableW(L"APPDATA", &path[0], size) : 0;
	if (!length || length >= size)
		return {};
	path.resize(length);
	return path + L"\\EZSound";
}

class Journal
{
public:
	explicit Journal(std::wstring directory)
		: directory_(std::move(directory)), path_(directory_ + L"\\capture-format.restore") {}

	HRESULT acquire(HANDLE& lock, bool createDirectory) const
	{
		if (directory_.empty())
			return E_FAIL;
		if (createDirectory && !CreateDirectoryW(directory_.c_str(), nullptr) &&
			GetLastError() != ERROR_ALREADY_EXISTS)
			return lastError();

		// The lock file is stable across atomic renames and process crashes.
		const auto file = CreateFileW((path_ + L".lock").c_str(), GENERIC_READ | GENERIC_WRITE,
			0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return lastError();
		lock = file;
		return S_OK;
	}

	HRESULT save(const Record& record, bool updateOwned = false) const
	{
		if (record.version != 2 || !record.valid())
			return E_INVALIDARG;
		// One publisher holds the lock. A stale staging file can be overwritten after a crash.
		const auto staged = path_ + L".tmp";
		const auto file = CreateFileW(staged.c_str(), GENERIC_WRITE, 0, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return lastError();
		DWORD bytes = 0;
		HRESULT result = S_OK;
		if (!WriteFile(file, &record, sizeof(record), &bytes, nullptr) || !FlushFileBuffers(file))
			result = lastError();
		else if (bytes != sizeof(record))
			result = HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
		CloseHandle(file);
		// A new owner cannot replace a pending record. An existing owner may publish
		// its next transition while keeping the saved original and holding the lock.
		const DWORD flags = MOVEFILE_WRITE_THROUGH | (updateOwned ? MOVEFILE_REPLACE_EXISTING : 0);
		if (SUCCEEDED(result) && !MoveFileExW(staged.c_str(), path_.c_str(), flags))
			result = lastError();
		return result;
	}

	template<class Apply>
	HRESULT recover(Apply apply, HANDLE ownedLock = nullptr) const
	{
		if (directory_.empty())
			return E_FAIL;
		if (!ownedLock && GetFileAttributesW(path_.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD error = GetLastError();
			return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
				? S_FALSE : HRESULT_FROM_WIN32(error);
		}

		struct ScopedLock
		{
			HANDLE handle = nullptr;
			~ScopedLock() { if (handle) CloseHandle(handle); }
		} lock;
		if (!ownedLock)
		{
			const auto acquired = acquire(lock.handle, false);
			if (FAILED(acquired))
				return acquired;
		}

		Record record{};
		const auto loaded = read(record);
		if (loaded != S_OK)
			return loaded;
		const auto restored = apply(record);
		if (FAILED(restored))
			return restored;
		return DeleteFileW(path_.c_str()) ? S_OK : lastError();
	}

	// Callers hold the journal lock while reading or publishing a transition.
	HRESULT read(Record& record) const
	{
		const auto file = CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ,
			nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			const DWORD error = GetLastError();
			return error == ERROR_FILE_NOT_FOUND ? S_FALSE : HRESULT_FROM_WIN32(error);
		}
		constexpr DWORD legacySize = offsetof(Record, previous);
		LARGE_INTEGER length{};
		DWORD bytes = 0;
		const bool read = GetFileSizeEx(file, &length) &&
			(length.QuadPart == legacySize || length.QuadPart == sizeof(record)) &&
			ReadFile(file, &record, static_cast<DWORD>(length.QuadPart), &bytes, nullptr) &&
			bytes == length.QuadPart;
		CloseHandle(file);
		const bool expectedVersion = (bytes == legacySize && record.version == 1) ||
			(bytes == sizeof(record) && record.version == 2);
		return read && expectedVersion && record.valid() ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
	}

private:
	std::wstring directory_;
	std::wstring path_;
};
}}
