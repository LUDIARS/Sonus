// Raw facts of a WASAPI render endpoint for the device-info tables (WP-03; CONTRACTS.md D-226).
// Reads the MMDevice property store and, at open, the KSJACK description of the endpoint's
// connector, into WindowsEndpointRaw. No mapping decision is made here: a property that cannot be
// read stays "absent" and MapWindowsEndpoint (common/device_kind.hpp) yields UNKNOWN for it.
// Device thread only (COM initialised); non-RT except the rate-limited property re-read of
// WasapiOutputDevice::MaybeRefreshEndpoint (FINAL.md section 2, D-226). The name is never logged.
#ifndef SND_PLATFORM_SRC_WINDOWS_WASAPI_ENDPOINT_INFO_HPP
#define SND_PLATFORM_SRC_WINDOWS_WASAPI_ENDPOINT_INFO_HPP

#if defined(_WIN32)

#include <cstdint>

#include "common/device_kind.hpp"
#include "windows/windows_headers.hpp"

namespace snd::platform::detail::wasapi {

// withTopology: true at open / re-open (resets every field, also reads the KSJACK description and,
// when the enumerator property is absent, the bus from the connected device's id); false for a
// property-change re-read (resets and re-reads only the property-store fields, keeps the rest).
void ReadEndpointRaw(IMMDevice* dev, bool withTopology, WindowsEndpointRaw* out) noexcept;

// FNV-1a-64 of IMMDevice::GetId (HashEndpointId); 0 when the id cannot be read.
std::uint64_t EndpointIdHash(IMMDevice* dev) noexcept;

}  // namespace snd::platform::detail::wasapi

#endif  // defined(_WIN32)

#endif  // SND_PLATFORM_SRC_WINDOWS_WASAPI_ENDPOINT_INFO_HPP
