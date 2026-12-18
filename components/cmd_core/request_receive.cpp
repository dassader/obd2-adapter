#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/request_timing.hpp"
#include "request_io.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
std::uint32_t RequestIo::receive_wait_ms(const std::optional<std::uint64_t>& deadline) const {
    constexpr std::uint64_t kSliceMs = 10;
    constexpr std::uint64_t kMicrosPerMillisecond = 1000;
    if (!deadline) {
        return kSliceMs;
    }
    const auto kNow = clock().now_us();
    const auto kRemaining = kNow < *deadline ? *deadline - kNow : 0;
    if (!can_wait()) {
        return static_cast<std::uint32_t>(
            std::min(kSliceMs, (kRemaining / kMicrosPerMillisecond) +
                                   (kRemaining % kMicrosPerMillisecond == 0 ? 0 : 1)));
    }
    const auto kQuantum = bus().receive_timeout_quantum_us();
    const auto kSafeWait = kRemaining > kQuantum ? kRemaining - kQuantum : 0;
    return static_cast<std::uint32_t>(std::min(kSliceMs, kSafeWait / kMicrosPerMillisecond));
}
can::BusResult RequestIo::receive_tail(can::Frame& frame, std::uint64_t deadline_us) const {
    constexpr std::uint64_t kPollUs = 100;
    for (;;) {
        service_periodic();
        const auto kRead = bus().receive(frame, 0, control());
        if (kRead != can::BusResult::kTimeout) {
            return kRead;
        }
        const auto kNow = clock().now_us();
        if (kNow >= deadline_us) {
            return can::BusResult::kTimeout;
        }
        const auto kNext = kNow + std::min(kPollUs, deadline_us - kNow);
        if (!context_.waiter->wait_until(kNext, control())) {
            return can::BusResult::kCancelled;
        }
    }
}
std::optional<std::uint64_t> RequestIo::receive_deadline(std::optional<std::uint64_t> deadline,
                                                         std::size_t sent) const {
    const auto kPeriodic =
        context_.periodic == nullptr ? std::nullopt : context_.periodic->next_deadline_us(false);

    if (kPeriodic && (sent != 0 || *kPeriodic > clock().now_us()) &&
        (!deadline || *kPeriodic < *deadline)) {
        deadline = kPeriodic;
    }
    return deadline;
}
can::BusResult RequestIo::receive_once(can::Frame& frame,
                                       const std::optional<std::uint64_t>& deadline) const {
    if (context_.bus == nullptr || context_.clock == nullptr) {
        return can::BusResult::kClosed;
    }
    const auto kDeadline = receive_deadline(deadline, service_periodic());
    const auto kWait = receive_wait_ms(kDeadline);
    const auto kRead = kDeadline && can_wait() && kWait == 0
                           ? receive_tail(frame, *kDeadline)
                           : bus().receive(frame, kWait, control());
    return kRead;
}
can::BusResult RequestIo::receive(can::Frame& frame,
                                  const std::optional<std::uint64_t>& deadline) const {
    for (;;) {
        const auto kRead = receive_once(frame, deadline);
        if (context_.periodic == nullptr || !context_.periodic->observe(kRead, frame)) {
            return kRead;
        }
    }
}
bool RequestIo::interrupted() const {
    return control() != nullptr && control()->stop_requested();
}
std::optional<Execution> RequestIo::wait_until(std::uint64_t deadline_us) const {
    if (context_.waiter == nullptr) {
        return error("?");
    }
    for (;;) {
        const auto kNext = receive_deadline(deadline_us, service_periodic()).value_or(deadline_us);
        if (!context_.waiter->wait_until(kNext, control())) {
            return stopped();
        }
        if (clock().now_us() >= deadline_us) {
            return std::nullopt;
        }
    }
}
std::optional<Execution> RequestIo::wait_request_interval(std::uint64_t interval_us) const {
    if (context_.timing == nullptr) {
        return std::nullopt;
    }
    const auto kDeadline = context_.timing->next_request_deadline(interval_us);
    if (!kDeadline) {
        return std::nullopt;
    }
    if (clock().now_us() < *kDeadline) {
        if (const auto kFailed = wait_until(*kDeadline)) {
            return kFailed;
        }
    }
    context_.timing->consume();
    return std::nullopt;
}
void RequestIo::record_response(std::uint64_t at_us) const {
    if (context_.timing != nullptr) {
        context_.timing->response_received(at_us);
    }
}
void RequestIo::note_valid_response() const {
    if (context_.valid_response_observed != nullptr) {
        *context_.valid_response_observed = true;
    }
}
}
