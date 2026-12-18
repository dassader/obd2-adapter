#include "host_link/wifi_scan.hpp"

#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_wifi_types_generic.h"
#include "host_link/wireless.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace obd2::link::detail {
namespace {
esp_err_t read_networks(WifiScan& result) {
    std::uint16_t count{};
    if (const auto kStatus = esp_wifi_scan_get_ap_num(&count); kStatus != ESP_OK) {
        return kStatus;
    }
    result.count = std::min(static_cast<std::size_t>(count), result.networks.size());
    for (auto& network : std::span{result.networks}.first(result.count)) {
        wifi_ap_record_t record{};
        if (const auto kStatus = esp_wifi_scan_get_ap_record(&record); kStatus != ESP_OK) {
            return kStatus;
        }
        std::ranges::copy(std::span{record.ssid}, network.ssid.begin());
        std::ranges::copy(std::span{record.bssid}, network.bssid.begin());
        network.ssid.back() = '\0';
        network.rssi = record.rssi;
        network.channel = record.primary;
        network.security = static_cast<std::uint8_t>(record.authmode);
    }
    return ESP_OK;
}
esp_err_t perform_scan(WifiScan& result) {
    wifi_scan_config_t config{};
    config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    constexpr std::uint32_t kMinimumDwellMs = 40;
    constexpr std::uint32_t kMaximumDwellMs = 80;
    config.scan_time.active.min = kMinimumDwellMs;
    config.scan_time.active.max = kMaximumDwellMs;
    if (const auto kStatus = esp_wifi_scan_start(&config, true); kStatus != ESP_OK) {
        return kStatus;
    }
    return read_networks(result);
}
}
esp_err_t scan_radio(WifiScan& result) {
    result.count = 0;
    const bool kTemporaryStation = mode() == Mode::kAccessPoint;
    if (kTemporaryStation && esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) {
        return ESP_FAIL;
    }
    const auto kStatus = perform_scan(result);
    static_cast<void>(esp_wifi_clear_ap_list());
    if (kTemporaryStation && esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK) {
        return ESP_FAIL;
    }
    return kStatus;
}
}
