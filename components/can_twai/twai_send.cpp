#include "can_core/bus.hpp"
#include "can_core/cancellation.hpp"
#include "can_twai/access.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "twai_bus_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
namespace obd2::can::twai_detail {
std::optional<std::uint64_t> stop_time(std::uint64_t now,
                                       std::optional<std::uint32_t> duration_ms) {
    if (!duration_ms) {
        return std::nullopt;
    }
    return now + std::min(std::uint64_t{*duration_ms} * kMicrosecondsPerMillisecond,
                          std::numeric_limits<std::uint64_t>::max() - now);
}
std::uint64_t remaining_until(std::optional<std::uint64_t> until, std::uint64_t now) {
    if (!until) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return now < *until ? *until - now : 0;
}

bool cancelled(Cancellation* cancellation) {
    return cancellation != nullptr && cancellation->stop_requested();
}

bool TwaiBus::request_abort() {
    portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&guard);

    const bool kIssued = tx_busy_.load() && obd2_twai_abort_pending(pins_.tx);
    if (kIssued) {
        guard_.cancel();
    }
    portEXIT_CRITICAL(&guard);
    return kIssued;
}

bool TwaiBus::cancel_pending() {
    constexpr std::uint32_t kAbortCompletionMs = 200;
    const Deadline kDeadline{kAbortCompletionMs};
    while (tx_busy_.load() && kDeadline.remaining() != 0) {

        if (!request_abort()) {
            break;
        }
        TransmitCompletion completion;
        static_cast<void>(xQueueReceive(completed_, &completion,
                                        std::min(kDeadline.remaining(), ticks(kRecoveryPollMs))));
    }
    return !tx_busy_.load();
}

BusResult TwaiBus::abort_transmit() {
    if (is_open() && cancel_pending()) {

        xQueueReset(completed_);
        tx_window_.reset();
        last_completed_us_ = 0;
        return BusResult::kOk;
    }
    auto preserved = status();
    const auto kStopped = close();
    if (kStopped == BusResult::kOk && preserved) {
        preserved->transmit_pending = false;
        preserved->transmit_completed_us = 0;
        retained_status_ = preserved;
    }
    return kStopped;
}

BusResult TwaiBus::send(const Frame& frame, std::uint32_t timeout_ms, bool wait_confirmation,
                        Cancellation* cancellation) {
    return send_with_options(
        frame, {.access_timeout_ms = timeout_ms, .wait_confirmation = wait_confirmation},
        cancellation);
}

BusResult TwaiBus::send_with_options(const Frame& frame, TransmitOptions options,
                                     Cancellation* cancellation) {
    if (!is_open()) {
        return BusResult::kClosed;
    }
    if (!valid_frame(frame)) {
        return BusResult::kInvalid;
    }
    if (cancelled(cancellation)) {
        return BusResult::kCancelled;
    }
    poll();
    const auto kStartedAt = static_cast<std::uint64_t>(esp_timer_get_time());
    const auto kStopAt = stop_time(kStartedAt, options.overall_timeout_ms);
    if (tx_busy_.load()) {

        const auto kWait = await_transmission(true, cancellation, kStopAt);
        if (kWait != BusResult::kOk) {
            return kWait;
        }
    }
    if (remaining_until(kStopAt, static_cast<std::uint64_t>(esp_timer_get_time())) == 0) {
        return BusResult::kConfirmationTimeout;
    }
    auto remaining = options;
    if (kStopAt) {
        const auto kLeft =
            remaining_until(kStopAt, static_cast<std::uint64_t>(esp_timer_get_time()));
        remaining.overall_timeout_ms = static_cast<std::uint32_t>(
            (kLeft + kMicrosecondsPerMillisecond - 1) / kMicrosecondsPerMillisecond);
    }
    const auto kSubmitted = submit_transmit(frame, remaining);
    return kSubmitted == BusResult::kOk
               ? await_transmission(options.wait_confirmation, cancellation, kStopAt)
               : kSubmitted;
}

BusResult TwaiBus::await_transmission(bool confirmation, Cancellation* cancellation,
                                      std::optional<std::uint64_t> stop_at) {
    for (;;) {
        if (cancelled(cancellation)) {
            return BusResult::kCancelled;
        }
        if (const auto kResult = transmission_result(confirmation, stop_at)) {
            return *kResult;
        }
        const auto kRemaining = transmit_remaining(stop_at);
        const auto kMillis = static_cast<std::uint32_t>(
            (kRemaining + kMicrosecondsPerMillisecond - 1) / kMicrosecondsPerMillisecond);

        TransmitCompletion completion;
        static_cast<void>(
            xQueuePeek(completed_, &completion, ticks(std::min(kMillis, kRecoveryPollMs))));
        poll();
    }
}

}
