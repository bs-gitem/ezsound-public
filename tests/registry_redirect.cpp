#include "ezRegistryNamespace.h"

#include <cstdio>

int wmain(int argc, wchar_t** argv)
{
    using namespace ez::registry;
    const auto redirected = argc == 2 && std::wstring(argv[1]) == L"redirected";
    const std::wstring root = redirected ? L"SOFTWARE\\EZSound\\SelfTest" : L"SOFTWARE\\EZSound";
    const auto expect = [](bool ok, const char* name) {
        if (!ok) std::fprintf(stderr, "FAIL %s\n", name);
        return ok;
    };
    bool ok = expect(privatePath(4, L"SOFTWARE\\DFX\\ezSoundDSP\\13\\23\\date_last_used")
                     == root + L"\\ezSoundDSP\\13\\23\\date_last_used", "read DSP session date through the selected branch");
    ok &= expect(mutationPath(4, L"Software\\DFX\\ezSoundDSP\\13\\23\\bass")
                 == root + L"\\ezSoundDSP\\13\\23\\bass", "write DSP setting through the selected branch");
    ok &= expect(mutationPath(4, L"SOFTWARE\\EZSound\\ezSoundDSP")
                 == root + L"\\ezSoundDSP", "direct production path cannot bypass the mapping");
    ok &= expect(mutationPath(4, L"Software\\DFX") == root, "tree operations are confined to the selected branch");
    ok &= expect(mutationPath(4, (root + L"\\ezSoundDSP").c_str())
                 == root + L"\\ezSoundDSP", "remapping is idempotent");
    ok &= expect(privatePath(2, L"SOFTWARE\\DFX\\23") == L"SOFTWARE\\DFX\\23", "machine driver reads keep their path");
    ok &= expect(mutationPath(4, L"SOFTWARE\\DFX\\..\\DFX").empty(), "reject traversal");
    if (ok) std::puts("PASS registry read, write, direct path, tree scope and machine driver path");
    return ok ? 0 : 1;
}
