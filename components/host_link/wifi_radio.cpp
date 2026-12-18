#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_wifi_types_generic.h"
#include "wifi_state.hpp"

namespace obd2::link::detail {
esp_err_t initialize_radio() {
    if (wifi_state().initialized) {
        return ESP_OK;
    }
    const wifi_init_config_t kConfig = WIFI_INIT_CONFIG_DEFAULT();
    if (const auto kResult = esp_wifi_init(&kConfig); kResult != ESP_OK) {
        return kResult;
    }
    wifi_state().initialized = true;
    return esp_wifi_set_storage(WIFI_STORAGE_RAM);
}
}
