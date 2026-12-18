#include "discovery.hpp"
#include "esp_err.h"
#include "esp_mac.h"
#include "host_link/wireless.hpp"
#include "nvs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace obd2::link {
namespace {
constexpr std::size_t kMacBytes = 6;
constexpr std::size_t kHexPerByte = 2;

constexpr auto* kNamespace = "link_mdns";
constexpr auto* kKey = "hostname";
std::atomic<bool>& hostname_changed() {
    static std::atomic<bool> changed{false};
    return changed;
}

bool valid_label(std::string_view name) {
    return !name.empty() && name.size() < kHostnameCapacity && name.front() != '-' &&
           name.back() != '-' &&
           std::ranges::all_of(
               name,
               [](char byte) {
                   return (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') ||
                          byte == '-';
               });
}
}
Hostname default_hostname() {
    std::array<std::uint8_t, kMacBytes> mac{};
    if (const auto kError = esp_read_mac(mac.data(), ESP_MAC_WIFI_STA); kError != ESP_OK) {
        return {};
    }
    Hostname name{};
    constexpr std::string_view kDigits = "0123456789abcdef";
    constexpr unsigned int kNibbleBits = 4;
    constexpr std::uint8_t kNibbleMask = 0x0F;
    for (std::size_t index = 0; index < mac.size(); ++index) {
        name.at(index * kHexPerByte) = kDigits.at(mac.at(index) >> kNibbleBits);
        name.at((index * kHexPerByte) + 1) = kDigits.at(mac.at(index) & kNibbleMask);
    }
    return name;
}

Hostname hostname() {
    nvs_handle_t handle{};
    if (nvs_open(kNamespace, NVS_READONLY, &handle) == ESP_OK) {
        Hostname name{};
        auto size = name.size();
        const auto kResult = nvs_get_str(handle, kKey, name.data(), &size);
        nvs_close(handle);
        if (kResult == ESP_OK && size > 1 && valid_label({name.data(), size - 1})) {
            return name;
        }
    }
    return default_hostname();
}

bool configure_hostname(std::string_view name) {
    if (name.size() >= kHostnameCapacity) {
        return false;
    }
    Hostname normalized{};
    std::ranges::transform(name, normalized.begin(), [](char byte) {
        return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte;
    });
    if (!name.empty() && !valid_label({normalized.data(), name.size()})) {
        return false;
    }
    nvs_handle_t handle{};
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool kSaved =
        nvs_set_str(handle, kKey, normalized.data()) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    if (kSaved) {
        hostname_changed() = true;
    }
    return kSaved;
}

bool take_hostname_change() {
    return hostname_changed().exchange(false);
}
}
