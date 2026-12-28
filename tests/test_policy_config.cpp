// SPDX-License-Identifier: AGPL-3.0-or-later
// EZS-081: each method of our PolicyConfig.h sits in the table slot that Windows uses. Fake objects only:
// no CoCreateInstance and no audio device. Run with tests/test_policy_config.py.
#include "PolicyConfig.h"   // first, so the header must include what it needs
#include <cstdio>
#include <cstring>

namespace {

struct Seen {
    const char* method = "";
    const void* first = nullptr;
    const void* second = nullptr;
    const void* third = nullptr;
    long long value = -1;
};
Seen seen;
int failures = 0;

HRESULT record(const char* method, const void* first = nullptr, const void* second = nullptr,
               const void* third = nullptr, long long value = -1) {
    seen = {method, first, second, third, value};
    return S_OK;
}

#define PLACE(name) HRESULT STDMETHODCALLTYPE name() { return record(#name); }

// No "override": if the header loses a slot, the fake still compiles and the run reports the wrong slot.
struct FakeConfig : IPolicyConfig {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    PLACE(unused1) PLACE(unused2) PLACE(unused3) PLACE(unused4) PLACE(unused5) PLACE(unused6)
    PLACE(unused7) PLACE(unused8) PLACE(unused9) PLACE(unused10) PLACE(unused11)
    HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR id, BOOL visible) {
        return record("SetEndpointVisibility", id, nullptr, nullptr, visible);
    }
};

struct FakeVista : IPolicyConfigVista {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    PLACE(unused1)
    HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR id, BOOL defaultFormat, WAVEFORMATEXTENSIBLE** format) {
        return record("GetDeviceFormat", id, format, nullptr, defaultFormat);
    }
    HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR id, WAVEFORMATEXTENSIBLE* endpoint, WAVEFORMATEXTENSIBLE* mix) {
        return record("SetDeviceFormat", id, endpoint, mix);
    }
    PLACE(unused2) PLACE(unused3) PLACE(unused4) PLACE(unused5) PLACE(unused6) PLACE(unused7)
    HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) {
        return record("SetDefaultEndpoint", id, nullptr, nullptr, role);
    }
    HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR id, BOOL visible) {
        return record("SetEndpointVisibility", id, nullptr, nullptr, visible);
    }
};

// Call the table entry at `index` as Windows does: the object first, then the arguments.
template <typename... Args>
void call(void* object, int index, Args... args) {
    using Method = HRESULT(STDMETHODCALLTYPE*)(void*, Args...);
    seen = {};
    reinterpret_cast<Method>((*static_cast<void***>(object))[index])(object, args...);
}

void expect(const char* what, const char* method, const void* first, const void* second, const void* third,
            long long value) {
    if (std::strcmp(seen.method, method) == 0 && seen.first == first && seen.second == second &&
        seen.third == third && seen.value == value)
        return;
    std::printf("FAIL: %s: ran '%s' with other arguments or in place of %s\n", what, seen.method, method);
    ++failures;
}

void expectId(const char* what, const GUID& actual, const GUID& wanted) {
    if (IsEqualGUID(actual, wanted)) return;
    std::printf("FAIL: wrong id: %s\n", what);
    ++failures;
}

} // namespace

int main() {
    expectId("CPolicyConfigClient", __uuidof(CPolicyConfigClient),
             {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}});
    expectId("CPolicyConfigVistaClient", __uuidof(CPolicyConfigVistaClient),
             {0x294935ce, 0xf637, 0x4e7c, {0xa4, 0x1b, 0xab, 0x25, 0x54, 0x60, 0xb8, 0x62}});
    expectId("IPolicyConfig", __uuidof(IPolicyConfig),
             {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}});
    expectId("IPolicyConfigVista", __uuidof(IPolicyConfigVista),
             {0x568b9108, 0x44bf, 0x40b4, {0x90, 0x06, 0x86, 0xaf, 0xe5, 0xb5, 0xa6, 0x20}});

    const PCWSTR id = L"fake endpoint";
    WAVEFORMATEXTENSIBLE endpoint{}, mix{};
    WAVEFORMATEXTENSIBLE* result = nullptr;

    FakeConfig config;
    void* object = static_cast<IPolicyConfig*>(&config);
    call(object, 14, id, BOOL(TRUE));
    expect("IPolicyConfig slot 14", "SetEndpointVisibility", id, nullptr, nullptr, TRUE);

    FakeVista vista;
    object = static_cast<IPolicyConfigVista*>(&vista);
    call(object, 4, id, BOOL(FALSE), &result);
    expect("IPolicyConfigVista slot 4", "GetDeviceFormat", id, &result, nullptr, FALSE);
    call(object, 5, id, &endpoint, &mix);
    expect("IPolicyConfigVista slot 5", "SetDeviceFormat", id, &endpoint, &mix, -1);
    call(object, 12, id, eCommunications);
    expect("IPolicyConfigVista slot 12", "SetDefaultEndpoint", id, nullptr, nullptr, eCommunications);
    call(object, 13, id, BOOL(TRUE));
    expect("IPolicyConfigVista slot 13", "SetEndpointVisibility", id, nullptr, nullptr, TRUE);

    std::printf("%s: table slots and ids\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
