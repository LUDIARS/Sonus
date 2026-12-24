#include "windows/wasapi_notification_client.hpp"

#include "windows/wasapi_guids.hpp"
#include "windows/windows_headers.hpp"  // HRESULT, PROPERTYKEY, SetEvent (the headers above are _WIN32-only)

namespace snd::platform::detail::wasapi {

HRESULT STDMETHODCALLTYPE NotificationClient::QueryInterface(REFIID riid, void** out) {
  if (out == nullptr) return E_POINTER;
  if (IsEqualIID(riid, kIidIUnknown) || IsEqualIID(riid, kIidIMMNotificationClient)) {
    *out = static_cast<IMMNotificationClient*>(this);
    AddRef();
    return S_OK;
  }
  *out = nullptr;
  return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE NotificationClient::AddRef() { return refs_.fetch_add(1, std::memory_order_relaxed) + 1u; }

ULONG STDMETHODCALLTYPE NotificationClient::Release() {
  // Owned by the device object: reaching 0 does not delete.
  return refs_.fetch_sub(1, std::memory_order_acq_rel) - 1u;
}

void NotificationClient::Signal() noexcept {
  HANDLE e = wake_.load(std::memory_order_acquire);
  if (e != nullptr) SetEvent(e);
}

HRESULT STDMETHODCALLTYPE NotificationClient::OnDeviceStateChanged(LPCWSTR, DWORD) {
  stateChanged_.store(true, std::memory_order_release);
  Signal();
  return S_OK;
}

HRESULT STDMETHODCALLTYPE NotificationClient::OnDeviceAdded(LPCWSTR) {
  stateChanged_.store(true, std::memory_order_release);  // a lost device may be back
  Signal();
  return S_OK;
}

HRESULT STDMETHODCALLTYPE NotificationClient::OnDeviceRemoved(LPCWSTR) {
  stateChanged_.store(true, std::memory_order_release);
  Signal();
  return S_OK;
}

HRESULT STDMETHODCALLTYPE NotificationClient::OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) {
  // Games follow the console role (eConsole), like GetDefaultAudioEndpoint(eRender, eConsole).
  if (flow == eRender && role == eConsole) {
    defaultChanged_.store(true, std::memory_order_release);
    Signal();
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE NotificationClient::OnPropertyValueChanged(LPCWSTR deviceId, const PROPERTYKEY key) {
  // Format changes in the control panel invalidate the stream
  // (AUDCLNT_E_DEVICE_INVALIDATED), which the device thread handles. A change of
  // a property the device info is built from (a kind can change without a
  // format change: "Configure speakers", a re-tasked jack) is only remembered
  // here; the device thread re-reads the store (MaybeRefreshEndpoint).
  // UNVERIFIED(not run on Windows): that "Configure speakers", a jack re-task and a rename arrive here
  // as OnPropertyValueChanged with one of the four keys PropertyKeyConcernsEndpointInfo accepts, and
  // with a deviceId equal, unit for unit, to IMMDevice::GetId of the open endpoint (the hashes are
  // compared).
  if (!PropertyKeyConcernsEndpointInfo(FromGuid(key.fmtid), static_cast<std::uint32_t>(key.pid))) return S_OK;
  const std::uint64_t open = endpointIdHash_.load(std::memory_order_acquire);
  if (!PropertyChangeIsForEndpoint(HashEndpointId(deviceId), open)) return S_OK;
  propertyChanged_.store(true, std::memory_order_release);
  Signal();
  return S_OK;
}

}  // namespace snd::platform::detail::wasapi
