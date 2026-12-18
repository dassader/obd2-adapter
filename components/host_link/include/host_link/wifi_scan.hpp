#ifndef OBD2_HOST_LINK_WIFI_SCAN_HPP
#define OBD2_HOST_LINK_WIFI_SCAN_HPP
#include "esp_err.h"
#include "host_link/wireless.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace obd2::link {
inline constexpr std::size_t kScanLimit = 24;
inline constexpr std::size_t kBssidLength = 6;
struct WifiNetwork {
    std::array<char, kSsidCapacity> ssid{};
    std::array<std::uint8_t, kBssidLength> bssid{};
    std::int8_t rssi{};
    std::uint8_t channel{};
    std::uint8_t security{};
};
struct WifiScan {
    std::array<WifiNetwork, kScanLimit> networks{};
    std::size_t count{};
};
[[nodiscard]] esp_err_t scan_wifi(WifiScan& result);
namespace detail {
[[nodiscard]] esp_err_t scan_radio(WifiScan& result);
}
}
#endif
