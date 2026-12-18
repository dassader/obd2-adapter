#ifndef OBD2_TP_SERVICE_HPP
#define OBD2_TP_SERVICE_HPP

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/command_extension.hpp"
#include "esp_err.h"

namespace obd2 {
[[nodiscard]] esp_err_t start_tp_service(can::Bus& bus, can::Clock& clock);
[[nodiscard]] cmd::CommandExtension& tp_service();
}
#endif
