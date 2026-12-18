#include "esp_err.h"
#include "host_link/wireless.hpp"
#include "nvs.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace obd2::link {
bool valid_credentials(const Credentials& credentials) {
    const auto* const kSsidEnd = std::ranges::find(credentials.ssid, '\0');
    const auto* const kPasswordEnd = std::ranges::find(credentials.password, '\0');
    if (kSsidEnd == credentials.ssid.begin() || kSsidEnd == credentials.ssid.end() ||
        kPasswordEnd == credentials.password.end()) {
        return false;
    }
    const auto kLength = std::distance(credentials.password.begin(), kPasswordEnd);
    constexpr std::ptrdiff_t kMinimumPassword = 8;
    constexpr std::ptrdiff_t kMaximumPassword = 63;
    return credentials.secured ? kLength >= kMinimumPassword && kLength <= kMaximumPassword
                               : kLength == 0;
}
bool load_credentials(bool access_point, Credentials& credentials) {
    nvs_handle_t handle{};
    if (nvs_open(access_point ? "link_ap" : "bench_wifi", NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    Credentials next;
    std::size_t ssid_size = next.ssid.size();
    std::size_t password_size = next.password.size();
    const bool kLoaded =
        nvs_get_str(handle, "ssid", next.ssid.data(), &ssid_size) == ESP_OK &&
        nvs_get_str(handle, "password", next.password.data(), &password_size) == ESP_OK;
    static_cast<void>(nvs_get_u8(handle, "channel", &next.channel));
    nvs_close(handle);
    next.secured = next.password.front() != '\0';
    if (!kLoaded || !valid_credentials(next)) {
        return false;
    }
    credentials = next;
    return true;
}
bool store_credentials(bool access_point, const Credentials& credentials) {
    if (!valid_credentials(credentials)) {
        return false;
    }
    nvs_handle_t handle{};
    if (nvs_open(access_point ? "link_ap" : "bench_wifi", NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool kStored = nvs_set_str(handle, "ssid", credentials.ssid.data()) == ESP_OK &&
                         nvs_set_str(handle, "password", credentials.password.data()) == ESP_OK &&
                         nvs_set_u8(handle, "channel", credentials.channel) == ESP_OK &&
                         nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return kStored;
}
}
