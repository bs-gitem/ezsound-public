// Shared stub bodies for the device-notification client class. Include after sndDevices.h / u_sndDevices.h, once per fixture.
#pragma once
CsndDevicesMMNotificationClient::CsndDevicesMMNotificationClient() : _cRef(1), _pEnumerator(nullptr), g_sndDevicesCallbacks_hdl(nullptr) {}
CsndDevicesMMNotificationClient::~CsndDevicesMMNotificationClient() {}
ULONG STDMETHODCALLTYPE CsndDevicesMMNotificationClient::AddRef() { return InterlockedIncrement(&_cRef); }
ULONG STDMETHODCALLTYPE CsndDevicesMMNotificationClient::Release() { return InterlockedDecrement(&_cRef); }
HRESULT STDMETHODCALLTYPE CsndDevicesMMNotificationClient::QueryInterface(REFIID, VOID** out) { *out = nullptr; return E_NOINTERFACE; }
HRESULT STDMETHODCALLTYPE CsndDevicesMMNotificationClient::OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) { return S_OK; }
HRESULT STDMETHODCALLTYPE CsndDevicesMMNotificationClient::OnDeviceAdded(LPCWSTR) { return S_OK; }
HRESULT STDMETHODCALLTYPE CsndDevicesMMNotificationClient::OnDeviceRemoved(LPCWSTR) { return S_OK; }
HRESULT STDMETHODCALLTYPE CsndDevicesMMNotificationClient::OnDeviceStateChanged(LPCWSTR, DWORD) { return S_OK; }
HRESULT STDMETHODCALLTYPE CsndDevicesMMNotificationClient::OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) { return S_OK; }
void CsndDevicesMMNotificationClient::SetPtHandle(PT_HANDLE* h) { g_sndDevicesCallbacks_hdl = h; }
