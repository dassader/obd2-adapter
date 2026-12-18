#ifndef OBD2_CAN2_SESSION_HPP
#define OBD2_CAN2_SESSION_HPP
#include "can_core/bus.hpp"
#include "esp_err.h"

namespace obd2 {
using ParallelBus = can::Bus* (*)();
[[nodiscard]] esp_err_t initialize_can2_session(ParallelBus acquire);
}
#endif
