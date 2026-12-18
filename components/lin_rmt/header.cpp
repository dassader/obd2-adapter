#include "driver.hpp"
#include "driver/mcpwm_cap.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "hal/mcpwm_types.h"
#include "lin_core/frame.hpp"
#include "soc/clk_tree_defs.h"

#include <cstdint>
#include <driver/mcpwm_types.h>
#include <freertos/idf_additions.h>
#include <freertos/projdefs.h>
#include <portmacro.h>
#include <soc/gpio_num.h>

namespace obd2::lin::rmt {
namespace {
bool edge([[maybe_unused]] mcpwm_cap_channel_handle_t channel,
          const mcpwm_capture_event_data_t* event, void* context) {
    auto& state = *static_cast<Capture*>(context);
    const Edge kEdge{.tick = event->cap_value,
                     .wall = static_cast<std::uint32_t>(esp_timer_get_time()),
                     .type =
                         event->cap_edge == MCPWM_CAP_EDGE_POS ? EdgeType::kHigh : EdgeType::kLow,
                     .epoch = state.epoch};
    BaseType_t wake = pdFALSE;
    if (xQueueSendFromISR(state.queue, &kEdge, &wake) != pdTRUE) {
        ++state.epoch;
    }
    return wake == pdTRUE;
}
void alarm(void* context) {
    const auto& state = *static_cast<Capture*>(context);
    const Edge kWake{.type = EdgeType::kWake};
    static_cast<void>(xQueueSend(state.queue, &kWake, 0));
}
// Open/close run on the command worker. Both slave channels share the one
// capture timer in MCPWM group 0, with separate inputs and ISR queues.
struct SharedTimer {
    mcpwm_cap_timer_handle_t handle{};
    unsigned users{};
};
SharedTimer& shared_timer() {
    static SharedTimer value;
    return value;
}
bool acquire_timer(Capture& state) {
    auto& shared = shared_timer();
    if (shared.users != 0) {
        ++shared.users;
        state.timer = shared.handle;
        return true;
    }
    mcpwm_capture_timer_config_t timer{};
    timer.clk_src = MCPWM_CAPTURE_CLK_SRC_XTAL;
    timer.resolution_hz = kMicros;
    std::uint32_t resolution{};
    if (mcpwm_new_capture_timer(&timer, &shared.handle) != ESP_OK) {
        return false;
    }
    if (mcpwm_capture_timer_get_resolution(shared.handle, &resolution) != ESP_OK ||
        resolution != kMicros || mcpwm_capture_timer_enable(shared.handle) != ESP_OK) {
        static_cast<void>(mcpwm_del_capture_timer(shared.handle));
        return false;
    }
    if (mcpwm_capture_timer_start(shared.handle) != ESP_OK) {
        static_cast<void>(mcpwm_capture_timer_disable(shared.handle));
        static_cast<void>(mcpwm_del_capture_timer(shared.handle));
        return false;
    }
    state.timer = shared.handle;
    shared.users = 1;
    return true;
}
bool resources(Capture& state, gpio_num_t pin) {
    mcpwm_capture_channel_config_t input{};
    input.gpio_num = pin;
    input.prescale = 1;
    input.flags.pos_edge = 1;
    input.flags.neg_edge = 1;
    const mcpwm_capture_event_callbacks_t kCallbacks{.on_cap = edge};
    return acquire_timer(state) &&
           mcpwm_new_capture_channel(state.timer, &input, &state.input) == ESP_OK &&
           mcpwm_capture_channel_register_event_callbacks(state.input, &kCallbacks, &state) ==
               ESP_OK;
}
}
bool Driver::start_edges(QueueHandle_t queue) {
    auto& state = capture_;
    state.queue = queue;
    esp_timer_create_args_t args{};
    args.callback = alarm;
    args.arg = &state;
    args.name = "lin_stop";
    if (esp_timer_create(&args, &state.wakeup) != ESP_OK || !resources(state, rx_)) {
        return false;
    }
    state.input_enabled = mcpwm_capture_channel_enable(state.input) == ESP_OK;
    return state.input_enabled;
}
bool Driver::wake_after(unsigned us) const {
    auto* timer = capture_.wakeup;
    static_cast<void>(esp_timer_stop(timer));
    return esp_timer_start_once(timer, us) == ESP_OK;
}
void Driver::stop_edges() {
    auto& state = capture_;
    if (state.input_enabled) {
        static_cast<void>(mcpwm_capture_channel_disable(state.input));
    }
    if (state.input != nullptr) {
        static_cast<void>(mcpwm_del_capture_channel(state.input));
    }
    if (state.timer != nullptr && --shared_timer().users == 0) {
        static_cast<void>(mcpwm_capture_timer_stop(state.timer));
        static_cast<void>(mcpwm_capture_timer_disable(state.timer));
        static_cast<void>(mcpwm_del_capture_timer(state.timer));
    }
    if (state.wakeup != nullptr) {
        static_cast<void>(esp_timer_stop_blocking(state.wakeup, portMAX_DELAY));
        static_cast<void>(esp_timer_delete(state.wakeup));
    }
    state = {};
}
}
