#include "can_core/bus.hpp"
#include "can_core/cancellation.hpp"
#include "esp_err.h"
#include "esp_twai.h"
#include "esp_twai_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/FreeRTOSConfig.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/twai_types.h"
#include "twai_bus_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
namespace obd2::can::twai_detail {
TickType_t ticks(std::uint32_t milliseconds) {
    const auto kTicks =
        (std::uint64_t{milliseconds} * configTICK_RATE_HZ + kMillisecondsPerSecond - 1) /
        kMillisecondsPerSecond;
    return static_cast<TickType_t>(std::min(kTicks, std::uint64_t{portMAX_DELAY - 1}));
}

BusResult TwaiBus::wait(QueueHandle_t queue, void* destination, const Deadline& deadline,
                        Cancellation* cancellation) {
    auto outcome = BusResult::kTimeout;
    for (;;) {
        if (cancelled(cancellation)) {
            return BusResult::kCancelled;
        }
        const auto kSlice = std::min(deadline.remaining(), ticks(kRecoveryPollMs));
        if (xQueueReceive(queue, destination, kSlice) == pdTRUE) {
            outcome = BusResult::kOk;
            break;
        }
        poll();
        if (deadline.remaining() == 0) {
            break;
        }
    }
    return cancelled(cancellation) ? BusResult::kCancelled : outcome;
}

BusResult TwaiBus::receive(Frame& frame, std::uint32_t timeout_ms, Cancellation* cancellation) {
    if (!is_open()) {
        return BusResult::kClosed;
    }
    poll();
    if (receive_fault_.exchange(false)) {
        return BusResult::kReceiveError;
    }
    if (lost_frames_.exchange(0) != 0) {
        return BusResult::kOverflow;
    }
    const Deadline kDeadline{timeout_ms};
    const auto kReceived = wait(received_, &frame, kDeadline, cancellation);

    if (kReceived != BusResult::kOk && receive_fault_.exchange(false)) {
        return BusResult::kReceiveError;
    }
    if (lost_frames_.exchange(0) != 0) {
        return BusResult::kOverflow;
    }
    return kReceived;
}

std::optional<BusStatus> TwaiBus::status() const {
    if (node_ == nullptr) {
        return retained_status_;
    }
    twai_node_status_t status{};
    twai_node_record_t record{};
    if (twai_node_get_info(node_, &status, &record) != ESP_OK) {
        return std::nullopt;
    }

    std::uint64_t completed_us = last_completed_us_;
    if (completed_ != nullptr) {
        TransmitCompletion completion{};
        if (xQueuePeek(completed_, &completion, 0) == pdTRUE && completion.success) {
            completed_us = completion.at_us;
        }
    }
    return BusStatus{.tx_errors = status.tx_error_count,
                     .rx_errors = status.rx_error_count,
                     .bus_errors = record.bus_err_num,
                     .bus_off = enabled_ && status.state == TWAI_ERROR_BUS_OFF,
                     .transmit_fault = tx_fault_.load(),
                     .transmit_pending = tx_busy_.load(),
                     .transmit_completed_us = completed_us,
                     .transmit_completed_is_exact = false};
}

void TwaiBus::discard_received() {
    if (received_ != nullptr) {
        xQueueReset(received_);
    }
    lost_frames_ = 0;
    receive_fault_ = false;
}

void TwaiBus::poll() {
    const auto kStatus = status();
    if (!is_open() || !kStatus) {
        return;
    }
    if (!kStatus->bus_off) {
        recovering_ = false;
    } else if (!recovering_) {
        recovering_ = twai_node_recover(node_) == ESP_OK;
    }
}

}
