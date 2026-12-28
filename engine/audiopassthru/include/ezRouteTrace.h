/*
EZ Sound
This file is part of EZ Sound, a fork of FxSound (AGPL-3.0). See LICENSE.
*/
#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <cstdint>
#include <memory>
#include <stdio.h>
#include <wchar.h>
#include <mutex>
#include <string>

// EZ Sound route trace (EZS-018). A diagnostic only.
//
// It answers one question: which endpoint does the engine open, from which call,
// with which result. It changes no behaviour.
//   - OFF unless the environment variable EZSOUND_ROUTE_TRACE names a file.
//     When it is not set, every call returns at once (one GetEnvironmentVariableW).
//   - ON: appends UTF-8 records and starts a new log at the configured size cap.
//     String fields are hashed before formatting, including fields from callers outside the engine.
//   - No registry, no network, no other output.
// Call it only from init, setup, restart and GUI selection code. Never from the
// per-buffer audio callback.
namespace ez { namespace trace {

// True when tracing is on. Callers use it to guard extra work that only the trace needs.
inline bool on()
{
	return GetEnvironmentVariableW(L"EZSOUND_ROUTE_TRACE", nullptr, 0) > 0;
}

inline bool enabled(wchar_t* path, DWORD pathChars)
{
	const DWORD n = GetEnvironmentVariableW(L"EZSOUND_ROUTE_TRACE", path, pathChars);
	return n > 0 && n < pathChars;
}

constexpr unsigned maxTraceBytes = 1024 * 1024;

template<class T>
struct Argument
{
	T value;
	explicit Argument(T input) : value(input) {}
	T get() const { return value; }
};

template<>
struct Argument<const wchar_t*>
{
	wchar_t value[24]{};
	explicit Argument(const wchar_t* input)
	{
		std::uint64_t hash = 14695981039346656037ULL;
		if (input != nullptr)
			for (const wchar_t* current = input; *current != L'\0'; ++current)
			{
				hash ^= static_cast<unsigned>(*current);
				hash *= 1099511628211ULL;
			}
		swprintf_s(value, L"#%016llx", static_cast<unsigned long long>(hash));
	}
	const wchar_t* get() const { return value; }
};

template<>
struct Argument<wchar_t*> : Argument<const wchar_t*>
{
	explicit Argument(wchar_t* input) : Argument<const wchar_t*>(input) {}
};

template<class Reset, class Append>
bool appendBounded(unsigned long long present, unsigned record, unsigned limit, Reset reset, Append append)
{
	if (record > limit)
		return false;
	if (present > limit - record && !reset())
		return false;
	return append();
}

template<class... Args>
void line(const wchar_t* fmt, Args... args)
{
	try
	{
		wchar_t path[MAX_PATH * 2];
		if (!enabled(path, static_cast<DWORD>(sizeof(path) / sizeof(path[0]))))
			return;

		wchar_t body[3072];
		_snwprintf_s(body, sizeof(body) / sizeof(body[0]), _TRUNCATE, fmt, Argument<Args>(args).get()...);

		SYSTEMTIME t;
		GetLocalTime(&t);
		wchar_t text[3300];
		_snwprintf_s(text, sizeof(text) / sizeof(text[0]), _TRUNCATE,
			L"%04d-%02d-%02d %02d:%02d:%02d.%03d pid=%lu tid=%lu %ls\r\n",
			t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
			GetCurrentProcessId(), GetCurrentThreadId(), body);

		char utf8[10000];
		const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8), nullptr, nullptr);
		if (bytes <= 1)
			return;

		static std::mutex guard;
		std::lock_guard<std::mutex> lock(guard);
		const HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return;
		LARGE_INTEGER size{};
		const DWORD record = static_cast<DWORD>(bytes - 1);
		if (GetFileSizeEx(file, &size))
			appendBounded(size.QuadPart, record, maxTraceBytes,
				[&] { return SetFilePointerEx(file, {}, nullptr, FILE_BEGIN) && SetEndOfFile(file); },
				[&] {
					DWORD written = 0;
					return SetFilePointerEx(file, {}, nullptr, FILE_END) &&
						WriteFile(file, utf8, record, &written, nullptr) && written == record;
				});
		CloseHandle(file);
	}
	catch (...)
	{
	}
}

// The endpoint id of a device, or L"(null)" / L"(GetId failed 0x...)". Read-only.
inline std::wstring deviceId(IMMDevice* device)
{
	if (device == nullptr)
		return L"(null)";
	LPWSTR id = nullptr;
	const HRESULT hr = device->GetId(&id);
	std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(id, CoTaskMemFree);
	if (FAILED(hr) || !owned)
	{
		wchar_t text[48];
		_snwprintf_s(text, sizeof(text) / sizeof(text[0]), _TRUNCATE, L"(GetId failed 0x%08lx)", static_cast<unsigned long>(hr));
		return text;
	}
	return std::wstring(owned.get());
}

}}
