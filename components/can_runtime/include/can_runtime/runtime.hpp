#ifndef OBD2_CAN_RUNTIME_RUNTIME_HPP
#define OBD2_CAN_RUNTIME_RUNTIME_HPP

#include "can_core/bus.hpp"
#include "esp_err.h"

namespace obd2::can {

[[nodiscard]] esp_err_t start_runtime(Bus& physical);
[[nodiscard]] Bus& legacy_port();
[[nodiscard]] Bus& tp_port();
}
#endif
