#include "config_nvs/initialize.hpp"

#include "esp_err.h"
#include "nvs_flash.h"
namespace obd2::config {
esp_err_t initialize_nvs() {
    return nvs_flash_init();
}
}
