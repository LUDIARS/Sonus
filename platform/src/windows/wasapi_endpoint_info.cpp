// Endpoint facts for the device-info tables (WP-03). See wasapi_endpoint_info.hpp.
//
// Every COM interface is held by ComPtr (released on every path), every PROPVARIANT by
// ScopedPropVariant (PropVariantClear), every CoTaskMemAlloc'ed string by ScopedCoTaskString
// (CoTaskMemFree). Any failed call or unexpected VARTYPE leaves its field absent.
//
// Windows only (CMake compiles it only on WIN32). The Windows headers are read before the guard on
// purpose: on another OS the file then fails to preprocess instead of becoming an empty
// translation unit, so a static-analysis run on Linux reports it as not analysed, like the other
// WASAPI units, rather than as a pass that checked nothing.
#include "windows/windows_headers.hpp"

#if defined(_WIN32)

#include "windows/wasapi_endpoint_info.hpp"

#include <devicetopology.h>

#include <cstddef>
#include <cstring>
#include <string_view>

#include "windows/com_ptr.hpp"
#include "windows/wasapi_endpoint_logic.hpp"
#include "windows/wasapi_guids.hpp"
#include "windows/wide_string.hpp"

namespace snd::platform::detail::wasapi {

namespace {

class ScopedPropVariant {
 public:
  ScopedPropVariant() noexcept { PropVariantInit(&value_); }
  ~ScopedPropVariant() { PropVariantClear(&value_); }
  ScopedPropVariant(const ScopedPropVariant&) = delete;
  ScopedPropVariant& operator=(const ScopedPropVariant&) = delete;

  PROPVARIANT* Put() noexcept { return &value_; }
  const PROPVARIANT& Value() const noexcept { return value_; }

 private:
  PROPVARIANT value_;
};

class ScopedCoTaskString {
 public:
  ScopedCoTaskString() noexcept = default;
  ~ScopedCoTaskString() { Reset(); }
  ScopedCoTaskString(const ScopedCoTaskString&) = delete;
  ScopedCoTaskString& operator=(const ScopedCoTaskString&) = delete;

  LPWSTR* Put() noexcept {
    Reset();
    return &text_;
  }
  const wchar_t* Get() const noexcept { return text_; }

 private:
  void Reset() noexcept {
    if (text_ != nullptr) CoTaskMemFree(text_);
    text_ = nullptr;
  }
  LPWSTR text_ = nullptr;
};

bool ReadUInt32(IPropertyStore* store, const PROPERTYKEY& key, std::uint32_t* out) noexcept {
  ScopedPropVariant v;
  if (FAILED(store->GetValue(key, v.Put())) || v.Value().vt != VT_UI4) return false;
  *out = static_cast<std::uint32_t>(v.Value().ulVal);
  return true;
}

// UTF-8 copy of a VT_LPWSTR property (truncated at a character boundary). false when the property
// is absent, of another type, or empty.
bool ReadString(IPropertyStore* store, const PROPERTYKEY& key, char* out, std::size_t bytes) noexcept {
  out[0] = '\0';
  ScopedPropVariant v;
  if (FAILED(store->GetValue(key, v.Put())) || v.Value().vt != VT_LPWSTR || v.Value().pwszVal == nullptr) {
    return false;
  }
  WideToUtf8(v.Value().pwszVal, out, bytes);
  return out[0] != '\0';
}

// The property-store fields. Returns whether the enumerator name was read (*bus is then its bus).
bool ReadProperties(IMMDevice* dev, WindowsEndpointRaw* raw, WinBus* bus) noexcept {
  ComPtr<IPropertyStore> store;
  if (FAILED(dev->OpenPropertyStore(STGM_READ, store.Put())) || !store) return false;
  std::uint32_t value = 0;
  if (ReadUInt32(store.Get(), kPkeyAudioEndpointFormFactor, &value)) raw->formFactor = value;
  if (ReadUInt32(store.Get(), kPkeyAudioEndpointPhysicalSpeakers, &value)) raw->physicalSpeakers = value;
  char text[256];
  // The pure parsers accept ASCII only; anything else gives None / Other.
  if (ReadString(store.Get(), kPkeyAudioEndpointJackSubType, text, sizeof(text))) {
    raw->jack = JackFromGuidString(std::string_view(text));
  }
  // UNVERIFIED(endpoint store exposes PKEY_Device_EnumeratorName): when it does not, the topology
  // path of ReadTopology is the fallback.
  bool busRead = false;
  if (ReadString(store.Get(), kPkeyDeviceEnumeratorName, text, sizeof(text))) {
    *bus = BusFromEnumerator(std::string_view(text));
    busRead = true;
  }
  char name[sizeof(raw->name)];
  if (ReadString(store.Get(), kPkeyDeviceFriendlyName, name, sizeof(name))) {
    std::memcpy(raw->name, name, sizeof(raw->name));
  }
  return busRead;
}

// The KSJACK description of the endpoint's connector and, when needBus, the bus from the id of the
// device the connector is connected to (the audio adapter's device path, "{2}.\\?\hdaudio#...").
// The id is taken with IConnector::GetDeviceIdConnectedTo (devicetopology.h:2615 in mingw-w64)
// instead of IPart -> topology object -> IDeviceTopology::GetDeviceId: mingw-w64 names that IPart
// method GetTopologyObjects (devicetopology.h:2405), the Windows SDK GetTopologyObject, so a call
// by name cannot compile with both. UNVERIFIED(GetDeviceIdConnectedTo returns the same device path
// as the topology object's GetDeviceId): no Windows machine here.
void ReadTopology(IMMDevice* dev, bool needBus, WindowsEndpointRaw* raw) noexcept {
  ComPtr<IDeviceTopology> topology;
  if (FAILED(dev->Activate(kIidIDeviceTopology, CLSCTX_ALL, nullptr, topology.PutVoid())) || !topology) return;
  ComPtr<IConnector> own;
  if (FAILED(topology->GetConnector(0, own.Put())) || !own) return;
  if (needBus) {
    ScopedCoTaskString id;
    if (SUCCEEDED(own->GetDeviceIdConnectedTo(id.Put())) && id.Get() != nullptr) {
      char path[256];
      WideToUtf8(id.Get(), path, sizeof(path));
      if (path[0] != '\0') raw->bus = BusFromEnumerator(std::string_view(path));
    }
  }
  ComPtr<IConnector> other;
  if (FAILED(own->GetConnectedTo(other.Put())) || !other) return;
  ComPtr<IPart> part;
  if (FAILED(other->QueryInterface(kIidIPart, part.PutVoid())) || !part) return;
  ComPtr<IKsJackDescription> jacks;
  if (FAILED(part->Activate(CLSCTX_INPROC_SERVER, kIidIKsJackDescription, jacks.PutVoid())) || !jacks) return;
  UINT count = 0;
  if (FAILED(jacks->GetJackCount(&count)) || count == 0u) return;
  // UNVERIFIED(not run on Windows): that jack 0 of the connected part describes this endpoint (a
  // part with several jacks is read through its first one only).
  KSJACK_DESCRIPTION desc;
  std::memset(&desc, 0, sizeof(desc));
  if (FAILED(jacks->GetJackDescription(0, &desc))) return;
  raw->genLocation = KsJackEnumToByte(static_cast<long long>(desc.GenLocation));
  raw->portConnection = KsJackEnumToByte(static_cast<long long>(desc.PortConnection));
  raw->connectionType = KsJackEnumToByte(static_cast<long long>(desc.ConnectionType));
}

}  // namespace

void ReadEndpointRaw(IMMDevice* dev, bool withTopology, WindowsEndpointRaw* out) noexcept {
  if (out == nullptr) return;
  if (withTopology) {
    *out = WindowsEndpointRaw{};
  } else {
    ResetPropertyStoreFields(out);
  }
  if (dev == nullptr) return;
  WinBus bus = WinBus::Unknown;
  const bool busRead = ReadProperties(dev, out, &bus);
  out->bus = ChooseBus(busRead, bus, out->bus);
  if (withTopology) ReadTopology(dev, !busRead, out);
}

std::uint64_t EndpointIdHash(IMMDevice* dev) noexcept {
  if (dev == nullptr) return 0u;
  ScopedCoTaskString id;
  if (FAILED(dev->GetId(id.Put())) || id.Get() == nullptr) return 0u;
  return HashEndpointId(id.Get());
}

}  // namespace snd::platform::detail::wasapi

#endif  // defined(_WIN32)
