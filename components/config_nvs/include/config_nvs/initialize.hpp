#ifndef OBD2_CONFIG_NVS_INITIALIZE_HPP
#define OBD2_CONFIG_NVS_INITIALIZE_HPP
#include "esp_err.h"
namespace obd2::config {

[[nodiscard]] esp_err_t initialize_nvs();
}
#endif
