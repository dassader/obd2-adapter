#include "driver.hpp"
#include "driver/gpio.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_types.h"
#include "esp_err.h"
#include "freertos/semphr.h"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "pulse.hpp"
#include "soc/clk_tree_defs.h"
#include "soc/soc_caps.h"

#include <cstdint>
#include <driver/rmt_common.h>
#include <freertos/projdefs.h>
#include <portmacro.h>

namespace obd2::lin::rmt {
namespace {
bool completed([[maybe_unused]] rmt_channel_handle_t channel, const rmt_rx_done_event_data_t* event,
               void* context) {
    auto& state = *static_cast<Receiver*>(context);
    state.count = gpio_get_level(state.pin) != 0 ? event->num_symbols : 0;
    BaseType_t wake = pdFALSE;
    static_cast<void>(xSemaphoreGiveFromISR(state.done, &wake));
    return wake == pdTRUE;
}
}
bool Driver::start_capture() {
    auto& state = rx_state_;
    state.pin = rx_;
    state.done = xSemaphoreCreateBinaryStatic(&state.done_storage);

    rmt_rx_channel_config_t config{};
    config.gpio_num = rx_;
    config.clk_src = RMT_CLK_SRC_DEFAULT;
    config.resolution_hz = pulse_clock(baud_);
    config.mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL;
    const rmt_rx_event_callbacks_t kCallbacks{.on_recv_done = completed};
    if (state.done == nullptr || rmt_new_rx_channel(&config, &state.channel) != ESP_OK ||
        rmt_rx_register_event_callbacks(state.channel, &kCallbacks, &state) != ESP_OK) {
        return false;
    }
    state.enabled = rmt_enable(state.channel) == ESP_OK;
    return state.enabled;
}
void Driver::stop_capture() {
    auto& state = rx_state_;
    if (state.enabled) {
        static_cast<void>(rmt_disable(state.channel));
    }
    if (state.channel != nullptr) {
        static_cast<void>(rmt_del_channel(state.channel));
    }
    if (state.done != nullptr) {
        vSemaphoreDelete(state.done);
    }
    state = {};
}
void Driver::cancel_capture() {
    auto& state = rx_state_;
    if (state.enabled && rmt_disable(state.channel) == ESP_OK) {
        state.enabled = rmt_enable(state.channel) == ESP_OK;
    }
}
bool Driver::arm_capture(unsigned baud) {
    auto& state = rx_state_;
    static_cast<void>(xSemaphoreTake(state.done, 0));
    state.count = 0;
    constexpr unsigned kIdleBits = 48;
    constexpr unsigned kNanoseconds = 1000000000;
    rmt_receive_config_t config{};
    config.signal_range_max_ns =
        static_cast<unsigned>(std::uint64_t{kIdleBits} * kNanoseconds / baud);
    return rmt_receive(state.channel, state.symbols.data(), sizeof(state.symbols), &config) ==
           ESP_OK;
}
Result Driver::finish_capture(Frame& frame, unsigned baud) {
    auto& state = rx_state_;
    constexpr unsigned kMaxWaitMs = 250;
    if (xSemaphoreTake(state.done, pdMS_TO_TICKS(kMaxWaitMs)) != pdTRUE) {
        cancel_capture();
        return Result::kError;
    }
    if (state.count == 0 || state.count >= state.symbols.size()) {
        return Result::kError;
    }
    auto& last = state.symbols.at(state.count - 1U);
    if (last.duration1 != 0 && last.duration0 == 0) {
        last.level1 = 1;
    }
    return decode(std::span{state.symbols}.first(state.count), frame, baud);
}
}
