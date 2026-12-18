#include "can_core/bus.hpp"
#include "can_twai/twai_bus.hpp"
#include "driver/gpio.h"
#include "esp_err.h"
#include "hal/gpio_types.h"
#include "soc/gpio_num.h"
#include "soc/soc_caps.h"
#include "twai_bus_internal.hpp"

#include <array>
#include <cstddef>
namespace obd2::can {
bool twai_detail::TwaiBus::configure(int tx, int rx) {
    pins_ = {.tx = tx, .rx = rx};
    return idle_tx();
}
bool twai_detail::TwaiBus::idle_tx() const {
    const auto kPin = static_cast<gpio_num_t>(pins_.tx);
    return gpio_set_level(kPin, 1) == ESP_OK &&
           gpio_set_direction(kPin, GPIO_MODE_OUTPUT) == ESP_OK;
}
Bus* twai_bus(std::size_t slot, int tx, int rx) {
    static std::array<twai_detail::TwaiBus, SOC_TWAI_CONTROLLER_NUM> drivers{};
    if (slot >= drivers.size() || !drivers.at(slot).configure(tx, rx)) {
        return nullptr;
    }
    return &drivers.at(slot);
}
}
