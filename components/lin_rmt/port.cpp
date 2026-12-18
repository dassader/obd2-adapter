#include "lin_rmt/port.hpp"

#include "driver.hpp"
#include "driver/gpio.h"
#include "esp_err.h"
#include "hal/gpio_types.h"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "soc/gpio_num.h"

#include <array>
#include <cstddef>
namespace obd2::lin {
bool rmt::Driver::idle() const {
    return gpio_set_direction(rx_, GPIO_MODE_INPUT) == ESP_OK && gpio_set_level(tx_, 1) == ESP_OK &&
           gpio_set_direction(tx_, GPIO_MODE_OUTPUT) == ESP_OK;
}
bool rmt::Driver::configure(int tx, int rx) {
    tx_ = static_cast<gpio_num_t>(tx);
    rx_ = static_cast<gpio_num_t>(rx);
    return idle();
}
Capabilities rmt::Driver::capabilities() const {
    constexpr unsigned kMinimum = 1000;
    constexpr unsigned kMaximum = 20000;
    return {.min_baud = kMinimum, .max_baud = kMaximum, .master = true, .slave = true};
}
bool rmt::Driver::open(Role role, unsigned baud, Connection connection) {
    role_ = role;
    baud_ = baud;
    connection_ = connection;
    if (!start_transmitter() || !(role == Role::kMaster ? start_capture() : start_slave())) {
        close();
        return false;
    }
    return true;
}
void rmt::Driver::close() {
    if (role_ == Role::kSlave) {
        stop_slave();
    } else {
        stop_capture();
    }
    stop_transmitter();
    static_cast<void>(idle());
    role_ = Role::kClosed;
    connection_ = {};
}
Bus* rmt_bus(std::size_t slot, int tx, int rx) {
    // One 48-symbol block per direction per port. The ESP-IDF driver
    // refills/drains half-blocks during longer frames (up to 56 symbols).
    constexpr std::size_t kPorts = 2;
    static std::array<rmt::Driver, kPorts> drivers{};
    if (slot >= drivers.size() || !drivers.at(slot).configure(tx, rx)) {
        return nullptr;
    }
    return &drivers.at(slot);
}
}
