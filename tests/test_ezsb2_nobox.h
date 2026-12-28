// Force-included (cl /FI) into every production-path fixture. The production NOT_OKAY macro (codedefs.h) opens a
// MessageBox with the source line as its title. A test must never open a window, so the box becomes a counted line
// on stderr. A test that wants to know if NOT_OKAY ran reads ezBoxCount.
#pragma once
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include <crtdbg.h>
static int ezBoxCount = 0;
static int ezTestBoxW(const wchar_t* text, const wchar_t* caption) { ++ezBoxCount; std::fwprintf(stderr, L"[no-window] NOT_OKAY at %ls line %ls\n", text, caption); return IDOK; }
static int ezTestBoxA(const char* text, const char* caption) { ++ezBoxCount; std::fprintf(stderr, "[no-window] NOT_OKAY at %s line %s\n", text, caption); return IDOK; }
#define MessageBoxW(h, t, c, f) ezTestBoxW((t), (c))
#define MessageBoxA(h, t, c, f) ezTestBoxA((t), (c))
#define MessageBox(h, t, c, f) ezTestBoxW((t), (c))
