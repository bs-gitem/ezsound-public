// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// EZ Sound's own declaration of the undocumented Windows "PolicyConfig" COM interfaces (AudioSes.dll).
// The ids and the order of the table slots are facts about Windows. No source text is copied. Checked in:
//   IPolicyConfig:      github.com/AndreMiras/pycaw (MIT) pycaw/api/policyconfig/__init__.py @ fb0e9d8
//                       github.com/File-New-Project/EarTrumpet (MIT, with named excluded entities)
//                       EarTrumpet/Interop/MMDeviceAPI/IPolicyConfig.cs @ 00770d3
//   IPolicyConfigVista: github.com/rainmeter/rainmeter (GPL-2.0) Library/MeasureAudio.cpp @ 35c3c1b
//                       github.com/xenolightning/AudioSwitcher (MS-PL) AudioSwitcher.AudioApi.CoreAudio/
//                       Internal/Interfaces/IPolicyConfigVista.cs @ 653c9e8
//
// Only the methods that EZ Sound calls have a real signature. Each "unused" entry only holds a place in the
// table, so that the next method keeps its slot. Never call one.

#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>

struct __declspec(uuid("870af99c-171d-4f9e-af0d-e63df40c2bc9")) CPolicyConfigClient;
struct __declspec(uuid("294935ce-f637-4e7c-a41b-ab255460b862")) CPolicyConfigVistaClient;

struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfig : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE unused1() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused2() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused3() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused4() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused5() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused6() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused7() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused8() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused9() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused10() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused11() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR endpointId, BOOL visible) = 0;
};

struct __declspec(uuid("568b9108-44bf-40b4-9006-86afe5b5a620")) IPolicyConfigVista : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE unused1() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR endpointId, BOOL defaultFormat,
                                                      WAVEFORMATEXTENSIBLE** format) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR endpointId, WAVEFORMATEXTENSIBLE* endpointFormat,
                                                      WAVEFORMATEXTENSIBLE* mixFormat) = 0;
    virtual HRESULT STDMETHODCALLTYPE unused2() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused3() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused4() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused5() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused6() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused7() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR endpointId, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR endpointId, BOOL visible) = 0;
};
