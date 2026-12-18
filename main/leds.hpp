#ifndef OBD2_LEDS_HPP
#define OBD2_LEDS_HPP
#include "bus_manager/manager.hpp"
#include "esp_err.h"

#include <cstddef>
#include <cstdint>
#include <optional>
namespace obd2::board {
[[nodiscard]] std::optional<std::uint32_t> led_duty(std::size_t index);
[[nodiscard]] esp_err_t start_leds(const bus::Manager& manager);
}
#endif
