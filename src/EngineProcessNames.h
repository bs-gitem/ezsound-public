#pragma once
#include <cwchar>
#include "EZEdition.h"

namespace ez::engine {
inline bool isProcessorExe(const wchar_t* exe, bool includeCurrentProduct = true)
{
    constexpr const wchar_t* others[]{
        L"FxSound.exe", L"BJSound.exe",
    };
    for (const auto* name : others)
        if (_wcsicmp(exe,name) == 0) return true;
    return includeCurrentProduct && _wcsicmp(exe,L"ezSound.exe") == 0;
}
}
