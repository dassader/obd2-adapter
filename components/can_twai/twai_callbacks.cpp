#include "can_core/bus.hpp"
#include "can_twai/access.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/twai_types.h"
#include "twai_bus_internal.hpp"

#include <atomic>
#include <cstdint>
namespace obd2::can::twai_detail {
bool TwaiBus::on_error([[maybe_unused]] twai_node_handle_t node,
                       const twai_error_event_data_t* event, void* argument) {
    auto& bus = *static_cast<TwaiBus*>(argument);

    if (event->err_flags.ack_err != 0) {
        bus.ack_error_events_.fetch_add(1);
    }
    if (event->err_flags.bit_err != 0) {
        bus.bit_error_events_.fetch_add(1);
    }
    if (!bus.tx_busy_.load()) {

        bus.receive_fault_ = true;
        return false;
    }

    if (event->err_flags.ack_err != 0 || event->err_flags.bit_err != 0) {
        // An error while signalling the first fault must not replace its location.
        if (!bus.tx_fault_.load()) {
            bus.tx_error_capture_ = obd2_twai_error_capture(bus.pins_.tx);
        }
        bus.tx_fault_ = true;
        bus.guard_.cancel();
    }
    if (event->err_flags.ack_err != 0 && !bus.tx_attempted_.load()) {
        bus.tx_attempt_us_ = static_cast<std::uint64_t>(esp_timer_get_time());
        bus.tx_attempted_ = true;
    }

    return false;
}

bool TwaiBus::on_state([[maybe_unused]] twai_node_handle_t node,
                       const twai_state_change_event_data_t* event, void* argument) {
    auto& bus = *static_cast<TwaiBus*>(argument);
    if (event->new_sta == TWAI_ERROR_BUS_OFF) {
        bus.bus_off_events_.fetch_add(1);
    }
    if (bus.tx_busy_.load() && event->new_sta == TWAI_ERROR_BUS_OFF) {
        bus.tx_fault_ = true;
    }
    return false;
}

bool TwaiBus::on_tx([[maybe_unused]] twai_node_handle_t node,
                    const twai_tx_done_event_data_t* event, void* argument) {
    auto& bus = *static_cast<TwaiBus*>(argument);
    BaseType_t awakened = pdFALSE;

    const bool kSuccess = bus.guard_.completed(event->is_tx_success);
    if (kSuccess) {
        bus.transmitted_frames_.fetch_add(1);
    }
    const TransmitCompletion kCompletion{.success = kSuccess,
                                         .at_us = static_cast<std::uint64_t>(esp_timer_get_time())};
    xQueueSendFromISR(bus.completed_, &kCompletion, &awakened);
    bus.tx_busy_ = false;
    return awakened == pdTRUE;
}

bool TwaiBus::on_rx(twai_node_handle_t node,
                    [[maybe_unused]] const twai_rx_done_event_data_t* event, void* argument) {
    auto& bus = *static_cast<TwaiBus*>(argument);
    Frame frame{};
    twai_frame_t hardware{};
    hardware.buffer = frame.data.data();
    hardware.buffer_len = frame.data.size();
    if (twai_node_receive_from_isr(node, &hardware) != ESP_OK || hardware.header.fdf != 0) {
        return false;
    }

    bus.received_frames_.fetch_add(1);
    frame.received_us = hardware.header.timestamp;
    frame.id = hardware.header.id;
    frame.dlc = static_cast<std::uint8_t>(hardware.header.dlc);
    frame.extended = hardware.header.ide != 0;
    frame.remote = hardware.header.rtr != 0;

    if (!can::receive_id_allows(bus.receive_id_width_, frame.extended)) {
        return false;
    }

    if (bus.acceptance_isr_enabled_ &&
        ((frame.id ^ bus.acceptance_pattern_) & bus.acceptance_mask_) != 0) {
        return false;
    }
    BaseType_t awakened = pdFALSE;
    if (xQueueSendFromISR(bus.received_, &frame, &awakened) != pdTRUE) {
        bus.lost_frames_.fetch_add(1);
    }
    return awakened == pdTRUE;
}
}
