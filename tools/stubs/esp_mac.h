#pragma once
#include "esp_err.h"

#include <cstdint>
#include <cstring>

inline constexpr int ESP_MAC_WIFI_STA = 0;
inline esp_err_t esp_read_mac(std::uint8_t* data, int) {
    constexpr std::uint8_t mac[]{0x01, 0x23, 0x45, 0xab, 0xcd, 0xef};
    std::memcpy(data, mac, sizeof(mac));
    return ESP_OK;
}
