#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/state.hpp"
#include "request_io.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
std::optional<Execution> RequestIo::send(const can::Frame& frame, bool confirm,
                                         std::optional<std::uint32_t> timeout_limit_ms) {
    const auto kTimeout = effective_transmit_timeout_ms(*state_);
    if (!kTimeout || context_.bus == nullptr) {
        return error("?");
    }
    last_transmit_ = {};
    const auto kBefore = bus().status();
    const auto kQueuedAt = clock().now_us();
    const auto kSent = bus().send_with_options(frame,
                                               {.access_timeout_ms = *kTimeout,
                                                .wait_confirmation = confirm,
                                                .overall_timeout_ms = timeout_limit_ms,
                                                .priority = priority_},
                                               control());
    if (kSent != can::BusResult::kOk) {
        return send_failure(kSent);
    }

    if (*kTimeout == 0) {
        return transmit_timeout(true);
    }
    if (confirm) {
        record_confirmed_send(kBefore, kQueuedAt);
    } else {
        record_async_send(kBefore, kQueuedAt);
    }
    return interrupted() ? std::optional{stopped()} : std::nullopt;
}
std::optional<Execution> RequestIo::send_control(const can::Frame& frame, bool confirm) {
    priority_ = can::TransmitClass::kControl;
    const auto kResult = send(frame, confirm);
    priority_ = can::TransmitClass::kData;
    return kResult;
}
std::optional<Execution> RequestIo::send_failure(can::BusResult result) const {
    if (result == can::BusResult::kCancelled) {
        return stopped();
    }
    if (result == can::BusResult::kTimeout || result == can::BusResult::kConfirmationTimeout) {
        return transmit_timeout(result == can::BusResult::kConfirmationTimeout);
    }
    return error(result == can::BusResult::kBusy ? "BUS BUSY" : "CAN ERROR");
}
void RequestIo::record_confirmed_send(const std::optional<can::BusStatus>& before,
                                      std::uint64_t queued_at_us) {
    const auto kStatus = bus().status();
    const bool kNewTimestamp = kStatus && kStatus->transmit_completed_us >= queued_at_us &&
                               kStatus->transmit_completed_us != 0 &&
                               (!before || before->transmit_completed_us == 0 ||
                                kStatus->transmit_completed_us != before->transmit_completed_us);
    last_transmit_.confirmed_us = kNewTimestamp ? kStatus->transmit_completed_us : clock().now_us();
    last_transmit_.confirmed_actual = kNewTimestamp && kStatus->transmit_completed_is_exact;
}
void RequestIo::record_async_send(const std::optional<can::BusStatus>& before,
                                  std::uint64_t queued_at_us) {
    last_transmit_.awaiting = true;
    last_transmit_.queued_at_us = queued_at_us;
    if (before) {
        last_transmit_.baseline_completed_us = before->transmit_completed_us;
        last_transmit_.baseline_valid = true;
    } else if (const auto kAfter = bus().status(); kAfter && kAfter->transmit_pending) {

        last_transmit_.baseline_completed_us = kAfter->transmit_completed_us;
        last_transmit_.baseline_valid = true;
    }
    capture_pending_confirmation();
}
void RequestIo::capture_pending_confirmation() const {
    if (!last_transmit_.awaiting || last_transmit_.confirmed_us || context_.bus == nullptr) {
        return;
    }
    const auto kStatus = bus().status();

    if (!kStatus || kStatus->transmit_pending || !last_transmit_.baseline_valid ||
        kStatus->transmit_completed_us == 0 ||
        kStatus->transmit_completed_us <= last_transmit_.baseline_completed_us ||
        kStatus->transmit_completed_us < last_transmit_.queued_at_us) {
        return;
    }
    last_transmit_.confirmed_us = kStatus->transmit_completed_us;
    last_transmit_.confirmed_actual = kStatus->transmit_completed_is_exact;
    last_transmit_.awaiting = false;
}
std::optional<std::uint64_t> RequestIo::confirmed_transmit_time() const {
    capture_pending_confirmation();
    return last_transmit_.confirmed_us;
}
bool RequestIo::confirmed_transmit_time_is_actual() const {
    capture_pending_confirmation();
    return last_transmit_.confirmed_us && last_transmit_.confirmed_actual;
}
}
