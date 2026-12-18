#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/passive_assembly.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "monitor_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd::monitor {
namespace {
constexpr std::uint32_t kReceiveSliceMs = 10;
constexpr std::uint64_t kMicrosPerMillisecond = 1000;
}
MonitorEnd CanMonitor::cancellation() const {
    return control_->reason() == StopReason::kDisconnected ? MonitorEnd::kDisconnected
                                                           : MonitorEnd::kStopped;
}
std::uint32_t CanMonitor::receive_timeout_ms() const {
    auto deadline = assembly_.next_deadline();
    if (j1939_receiver_) {
        const auto kTpDeadline = j1939_receiver_->next_deadline_us();
        if (kTpDeadline && (!deadline || *kTpDeadline < *deadline)) {
            deadline = kTpDeadline;
        }
    }
    if (clock_ == nullptr || !deadline) {
        return kReceiveSliceMs;
    }
    const auto kNow = clock_->now_us();
    if (*deadline <= kNow) {
        return 1;
    }
    const auto kRemainingUs = *deadline - kNow;
    const auto kRemainingMs = (kRemainingUs / kMicrosPerMillisecond) +
                              (kRemainingUs % kMicrosPerMillisecond == 0 ? 0 : 1);
    return kRemainingMs < kReceiveSliceMs ? static_cast<std::uint32_t>(kRemainingMs)
                                          : kReceiveSliceMs;
}
void CanMonitor::expire_strictly_before(std::uint64_t arrival_us) {
    if (arrival_us == 0) {
        return;
    }

    const auto kThreshold = arrival_us - 1;
    for (;;) {
        const auto kDeadline = assembly_.next_deadline();
        if (!kDeadline || *kDeadline > kThreshold) {
            return;
        }
        assembly_.expire(kThreshold);
    }
}
void CanMonitor::expire_assemblies() {
    if (clock_ == nullptr) {
        return;
    }
    const auto kNow = clock_->now_us();
    for (;;) {
        const auto kDeadline = assembly_.next_deadline();
        if (!kDeadline || *kDeadline > kNow) {
            return;
        }
        assembly_.expire(kNow);
    }
}
void CanMonitor::expire_j1939_before_routing(std::uint64_t arrival_us) {
    if (!j1939_receiver_ || arrival_us == 0) {
        return;
    }
    const auto kDeadline = j1939_receiver_->next_deadline_us();

    if (kDeadline && *kDeadline <= arrival_us) {
        expire_j1939(arrival_us);
    }
}
void CanMonitor::expire_j1939(std::uint64_t now_us) {
    if (!j1939_receiver_) {
        return;
    }
    static_cast<void>(j1939_receiver_->expire(
        now_us, [this](j1939::ResponseReceiver::SessionKey key, j1939::Pgn pgn) {
            if (j1939_filters_ != nullptr) {

                j1939_filters_->forget_transport(
                    pgn, {.source = key.peer, .destination = key.destination});
            }
        }));
    j1939_receiver_->release_completed();
}
can::BusResult CanMonitor::receive_frame(can::Frame& frame, std::size_t sent) {
    const auto kOrdinaryWait = receive_timeout_ms();
    const auto kPeriodic = periodic_ == nullptr ? std::nullopt : periodic_->next_deadline_us(true);
    if (!kPeriodic || clock_ == nullptr) {
        return bus_->receive(frame, kOrdinaryWait, control_);
    }
    const auto kNow = clock_->now_us();
    if (*kPeriodic <= kNow) {

        const bool kRetry = sent == 0 && periodic_ != nullptr && periodic_->last_poll_attempted();
        return bus_->receive(frame, kRetry ? kOrdinaryWait : 0, control_);
    }
    return receive_window(frame, kOrdinaryWait, {.started_us = kNow, .deadline_us = *kPeriodic});
}
can::BusResult CanMonitor::receive_window(can::Frame& frame, std::uint32_t ordinary_wait,
                                          const ReceiveWindow& window) {
    const auto kNow = window.started_us;
    const auto kRemaining = window.deadline_us - kNow;
    if (waiter_ == nullptr) {
        const auto kRounded = (kRemaining / kMicrosPerMillisecond) +
                              (kRemaining % kMicrosPerMillisecond == 0 ? 0 : 1);
        return bus_->receive(
            frame, static_cast<std::uint32_t>(std::min<std::uint64_t>(ordinary_wait, kRounded)),
            control_);
    }
    const auto kQuantum = bus_->receive_timeout_quantum_us();
    const auto kSafeWait = kRemaining > kQuantum ? kRemaining - kQuantum : 0;
    const auto kWaitMs = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(ordinary_wait, kSafeWait / kMicrosPerMillisecond));
    const auto kRead = bus_->receive(frame, kWaitMs, control_);
    if (kWaitMs != 0 || kRead != can::BusResult::kTimeout) {
        return kRead;
    }
    constexpr std::uint64_t kTailSliceUs = 100;
    if (!waiter_->wait_until(kNow + std::min(kTailSliceUs, kRemaining), control_)) {
        return can::BusResult::kCancelled;
    }

    return bus_->receive(frame, 0, control_);
}
void CanMonitor::expire_receivers() {
    expire_assemblies();
    if (clock_ != nullptr) {
        expire_j1939(clock_->now_us());
    }
}
can::BusResult CanMonitor::read_frame(can::Frame& frame) {
    const auto kSent = periodic_ == nullptr ? 0 : periodic_->poll(true, control_);
    const auto kRead = receive_frame(frame, kSent);
    if (periodic_ != nullptr) {
        periodic_->observe(kRead, frame);
    }
    return kRead;
}
MonitorEnd CanMonitor::receive(std::optional<std::uint16_t> remaining) {
    while (!remaining || *remaining != 0) {
        can::Frame frame{};
        const auto kRead = read_frame(frame);
        if (kRead == can::BusResult::kTimeout) {
            expire_receivers();
            continue;
        }
        if (const auto kEnd = accept(kRead, frame, remaining)) {
            return *kEnd;
        }
    }
    return control_->stop_requested() ? cancellation() : MonitorEnd::kCount;
}
std::optional<MonitorEnd> CanMonitor::accept(can::BusResult result, const can::Frame& frame,
                                             std::optional<std::uint16_t>& remaining) {
    switch (result) {
    case can::BusResult::kTimeout:
        return std::nullopt;
    case can::BusResult::kCancelled:
        return cancellation();
    case can::BusResult::kOverflow:
        return MonitorEnd::kOverflow;
    case can::BusResult::kReceiveError:
        return emit_line("CAN ERROR") ? std::nullopt : std::optional{MonitorEnd::kOutputFailure};
    case can::BusResult::kOk:
        break;
    case can::BusResult::kClosed:
    case can::BusResult::kConfirmationTimeout:
    case can::BusResult::kBusOff:
    case can::BusResult::kInvalid:
    case can::BusResult::kFailure:
    case can::BusResult::kBusy:
    default:
        return MonitorEnd::kFailure;
    }
    return accept_frame(frame, remaining);
}
std::optional<MonitorEnd> CanMonitor::accept_j1939_frame(const can::Frame& frame,
                                                         std::uint64_t arrival_us,
                                                         std::optional<std::uint16_t>& remaining) {
    bool count_message = false;
    if (const auto kEnd = emit_j1939(frame, count_message, arrival_us)) {
        return kEnd;
    }
    if (count_message && remaining) {
        --*remaining;
    }
    return std::nullopt;
}
std::optional<MonitorEnd> CanMonitor::accept_frame(const can::Frame& frame,
                                                   std::optional<std::uint16_t>& remaining) {
    const auto kArrivalUs = arrival_timestamp_us(frame, clock_);
    if (j1939_classified(frame)) {
        return accept_j1939_frame(frame, kArrivalUs, remaining);
    }

    if (!j1939_ && state_->receive_segmentation) {
        expire_strictly_before(kArrivalUs);
        static_cast<void>(assembly_.observe_flow(frame, kArrivalUs));
    }
    if (!visible(frame)) {
        return std::nullopt;
    }
    bool count_message = true;
    if (const auto kEnd = emit(frame, count_message, kArrivalUs)) {
        return kEnd;
    }
    if (count_message && remaining) {
        --*remaining;
    }
    return std::nullopt;
}
}
