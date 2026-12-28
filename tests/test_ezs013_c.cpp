#include "ezRegistryOperations.h"
#include <cstdio>
#include <string>

using namespace ez::registry;

bool test02_only_private_targets()
{
    unsigned calls = 0;
    std::wstring sibling = L"sentinel";
    const auto erase = [&](const wchar_t* path) -> LSTATUS {
        ++calls;
        if (std::wstring(path) == L"SOFTWARE\\DFX Demo")
            sibling.clear();
        return std::wstring(path) == L"SOFTWARE\\EZSound\\settings" ? ERROR_SUCCESS : ERROR_INVALID_NAME;
    };
    const wchar_t* rejected[] = {nullptr, L"", L"SOFTWARE\\DFX Demo", L"SOFTWARE\\DFX\\..\\Sibling",
        L"SOFTWARE\\EZSoundX\\settings", L"SOFTWARE\\DFX\\\\settings"};
    for (const auto* path : rejected)
        if (removeTree(4, path, erase) != ERROR_ACCESS_DENIED)
            return false;
    return removeTree(2, L"SOFTWARE\\DFX\\settings", erase) == ERROR_ACCESS_DENIED &&
        calls == 0 && sibling == L"sentinel" &&
        removeTree(4, L"SOFTWARE\\DFX\\settings", erase) == ERROR_SUCCESS && calls == 1;
}

bool test03_reports_delete_error()
{
    return removeTree(4, L"SOFTWARE\\DFX\\settings",
        [](const wchar_t*) -> LSTATUS { return ERROR_ACCESS_DENIED; }) == ERROR_ACCESS_DENIED &&
        removeTree(4, L"SOFTWARE\\DFX\\missing",
        [](const wchar_t*) -> LSTATUS { return ERROR_FILE_NOT_FOUND; }) == ERROR_SUCCESS;
}

bool test11_closes_failed_read_and_write()
{
    int opens = 0;
    int closes = 0;
    auto open = [&](int* key) -> LSTATUS { ++opens; *key = 12; return ERROR_SUCCESS; };
    auto close = [&](int key) -> LSTATUS { if (key == 12) ++closes; return ERROR_SUCCESS; };
    auto query = [](int) -> LSTATUS { return ERROR_MORE_DATA; };
    auto write = [](int) -> LSTATUS { return ERROR_ACCESS_DENIED; };
    return withKey<int>(open, query, close) == ERROR_MORE_DATA && closes == 1 &&
        withKey<int>(open, write, close) == ERROR_ACCESS_DENIED && opens == 2 && closes == 2;
}

int main()
{
    const bool scope = test02_only_private_targets();
    const bool errors = test03_reports_delete_error();
    const bool handles = test11_closes_failed_read_and_write();
    std::printf("02 %s\n03 %s\n11 %s\n", scope ? "PASS" : "FAIL", errors ? "PASS" : "FAIL",
        handles ? "PASS" : "FAIL");
    return scope && errors && handles ? 0 : 1;
}
