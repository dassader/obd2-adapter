#include "can_core/bus.hpp"
#include "can_core/transmit_window.hpp"
#include "can_twai/access.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "twai_bus_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
namespace obd2::can::twai_detail {
BusResult TwaiBus::submit_transmit(const Frame& frame, TransmitOptions options) {
    if (!is_open()) {
        return BusResult::kClosed;
    }
    if (!valid_frame(frame) || tx_busy_.load()) {
        return BusResult::kInvalid;
    }
    const auto kStopAt =
        stop_time(static_cast<std::uint64_t>(esp_timer_get_time()), options.overall_timeout_ms);
    xQueueReset(completed_);
    last_completed_us_ = 0;
    tx_storage_ = frame;
    tx_frame_ = {};
    tx_frame_.header.id = frame.id & kExtendedIdMask;
    tx_frame_.header.ide = frame.extended;
    tx_frame_.header.rtr = frame.remote;
    tx_frame_.header.dlc = frame.dlc & kDlcMask;
    tx_frame_.buffer = tx_storage_.data.data();

    tx_frame_.buffer_len = frame.remote ? 0 : frame.dlc;
    tx_error_capture_ = 0;
    tx_fault_ = false;
    tx_attempted_ = false;
    tx_window_.emplace(
        TransmitWindow::Start{.at_us = static_cast<std::uint64_t>(esp_timer_get_time()),
                              .access_ms = options.access_timeout_ms,
                              .stop_at_us = kStopAt});
    guard_.begin();
    tx_busy_ = true;
    const auto kSubmitted = result(twai_node_transmit(node_, &tx_frame_, 0));
    if (kSubmitted != BusResult::kOk) {
        tx_busy_ = false;
        const auto kStatus = status();
        return kStatus && kStatus->bus_off ? BusResult::kBusOff : kSubmitted;
    }
    submitted_frames_.fetch_add(1);
    return kSubmitted;
}

void TwaiBus::observe_access(bool confirmation) {
    if (!tx_window_) {
        return;
    }
    if (tx_attempted_.load()) {
        tx_window_->observe_access(tx_attempt_us_);
    }
    if (!confirmation && tx_busy_.load() && obd2_twai_access_available(pins_.tx)) {
        tx_window_->observe_access(static_cast<std::uint64_t>(esp_timer_get_time()));
    }
}

BusResult TwaiBus::complete_transmission(const TransmitCompletion& completion) {
    if (!tx_window_) {
        return BusResult::kFailure;
    }
    const auto kResult = tx_window_->completed(completion.success, completion.at_us);
    if (kResult == BusResult::kOk) {
        last_completed_us_ = completion.at_us;
    }
    return kResult;
}

std::uint64_t TwaiBus::transmit_remaining(std::optional<std::uint64_t> stop_at) const {
    const auto kNow = static_cast<std::uint64_t>(esp_timer_get_time());
    return tx_window_ ? std::min(tx_window_->remaining_us(kNow), remaining_until(stop_at, kNow))
                      : 0;
}

std::optional<BusResult> TwaiBus::transmission_result(bool confirmation,
                                                      std::optional<std::uint64_t> stop_at) {
    observe_access(confirmation);
    TransmitCompletion completion;
    if (xQueueReceive(completed_, &completion, 0) == pdTRUE) {
        return remaining_until(stop_at, completion.at_us) == 0 ? BusResult::kConfirmationTimeout
                                                               : complete_transmission(completion);
    }
    if (!tx_window_) {
        return BusResult::kFailure;
    }
    const auto& window = *tx_window_;
    if (transmit_remaining(stop_at) == 0) {

        return window.expired_result();
    }
    if (!confirmation && window.accessed()) {
        return BusResult::kOk;
    }
    return std::nullopt;
}

}
