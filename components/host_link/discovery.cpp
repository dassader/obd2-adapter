#include "discovery.hpp"

#include "esp_err.h"
#include "esp_log_color.h"
#include "esp_log_format.h"
#include "esp_log_level.h"
#include "esp_log_timestamp.h"
#include "esp_log_write.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "host_link/wireless.hpp"
#include "mdns.h"

#include <cstdint>

namespace obd2::link {
namespace {
constexpr std::int64_t kRetryUs = 5000000;
struct DiscoveryState {
    bool active{false};
    std::int64_t retry_at{};
};
DiscoveryState& discovery_state() {
    static DiscoveryState value;
    return value;
}

bool connected() {
    if (wifi_ipv4() == 0 || wifi_failed()) {
        return false;
    }
    if (mode() == Mode::kStation) {
        return true;
    }
    wifi_sta_list_t stations{};
    return mode() == Mode::kAccessPoint && esp_wifi_ap_get_sta_list(&stations) == ESP_OK &&
           stations.num != 0;
}
esp_err_t start() {
    const auto kHostname = hostname();
    if (kHostname.front() == 0) {
        return ESP_FAIL;
    }
    if (const auto kError = mdns_init(); kError != ESP_OK) {
        return kError;
    }
    auto error = mdns_hostname_set(kHostname.data());
    if (error == ESP_OK) {
        error = mdns_service_add(nullptr, "_obd", "_tcp", kCommandPort, nullptr, 0);
    }
    if (error == ESP_OK) {
        mdns_txt_item_t http{.key = "path", .value = "/"};
        error = mdns_service_add(nullptr, "_http", "_tcp", kWebPort, &http, 1);
    }
    if (error == ESP_OK) {
        mdns_txt_item_t ws{.key = "path", .value = "/ws"};
        error = mdns_service_add(nullptr, "_ws", "_tcp", kWebPort, &ws, 1);
    }
    if (error != ESP_OK) {
        mdns_free();
    } else {
        esp_log_write(ESP_LOG_INFO, "mdns", LOG_FORMAT(I, "%s.local TCP %u"), esp_log_timestamp(),
                      "mdns", kHostname.data(), static_cast<unsigned int>(kCommandPort));
    }
    return error;
}
}
void stop_discovery() {
    auto& state = discovery_state();
    if (state.active) {
        mdns_free();
        state.active = false;
    }
    state.retry_at = 0;
}
void refresh_discovery() {
    if (!connected()) {
        stop_discovery();
        return;
    }
    auto& state = discovery_state();
    // Keep all responder operations on the host link task. Services inherit its name.
    if (take_hostname_change() && state.active) {
        const auto kName = hostname();
        if (mdns_hostname_set(kName.data()) != ESP_OK) {
            stop_discovery();
        }
    }
    if (state.active || esp_timer_get_time() < state.retry_at) {
        return;
    }
    const auto kError = start();
    state.active = kError == ESP_OK;
    if (!state.active) {
        state.retry_at = esp_timer_get_time() + kRetryUs;
        esp_log_write(ESP_LOG_WARN, "mdns", LOG_FORMAT(W, "start failed: %s"), esp_log_timestamp(),
                      "mdns", esp_err_to_name(kError));
    }
}
}
