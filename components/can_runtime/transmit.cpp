#include "can_core/bus.hpp"
#include "runtime_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace obd2::can {
namespace {
std::uint64_t deadline(const Transmission& work) {
    const auto kBudget =
        std::uint64_t{work.options.overall_timeout_ms.value_or(work.options.access_timeout_ms)} *
        kMicrosPerMs;
    const auto kUntil =
        work.admitted_us +
        std::min(kBudget, std::numeric_limits<std::uint64_t>::max() - work.admitted_us);
    return std::min(kUntil, work.options.deadline_us.value_or(kUntil));
}
}

void Runtime::poll_transmit() {
    const auto kStatus = physical_->status();
    if (kStatus && kStatus->bus_off && !faulted_ && ports_.back().is_open()) {
        fault(BusResult::kBusOff);
    }
    if (!faulted_) {
        physical_->poll();
    }
    if (!pending_) {
        return;
    }
    auto& work = pending_->work;
    if (work.request != nullptr && work.request->cancelled.load()) {
        static_cast<void>(abort(pending_->port));
        return;
    }
    if (const auto kResult = physical_->poll_transmit(true)) {
        finish_transmit(*kResult);
        return;
    }
    publish_access();
    publish_status();
}
void Runtime::publish_access() {
    if (!pending_ || pending_->answered || pending_->work.options.wait_confirmation) {
        return;
    }
    auto& work = pending_->work;
    if (const auto kResult = physical_->poll_transmit(false)) {
        if (*kResult != BusResult::kOk) {
            finish_transmit(*kResult);
            return;
        }
        const auto kCompleted = physical_->status();
        if (kCompleted && !kCompleted->transmit_pending && kCompleted->transmit_completed_us != 0) {
            finish_transmit(BusResult::kOk);
            return;
        }
        auto* request = work.request;
        work.request = nullptr;
        pending_->answered = true;
        answer(ports_.at(pending_->port), *request, BusResult::kOk);
    }
}
void Runtime::finish_transmit(BusResult result) {
    if (!pending_) {
        return;
    }
    const auto kPending = *pending_;
    auto& endpoint = ports_.at(kPending.port);
    const auto kPhysical = physical_->status();
    if (result == BusResult::kOk && kPhysical && kPending.work.options.deadline_us &&
        kPhysical->transmit_completed_us >= *kPending.work.options.deadline_us) {
        result = BusResult::kConfirmationTimeout;
    }
    endpoint.status_.transmit_pending = kPhysical && kPhysical->transmit_pending;
    endpoint.status_.transmit_fault = result != BusResult::kOk;
    endpoint.status_.transmit_completed_us =
        result == BusResult::kOk && kPhysical ? kPhysical->transmit_completed_us : 0;
    endpoint.status_.transmit_completed_is_exact =
        kPhysical && kPhysical->transmit_completed_is_exact;
    pending_.reset();
    if (endpoint.status_.transmit_pending) {

        pending_ = kPending;
        pending_->answered = true;
        pending_->work.request = nullptr;
    }
    if (!kPending.answered) {
        answer(endpoint, *kPending.work.request, result);
    }
}
bool Runtime::waiting_cancelled(std::size_t port, const Transmission& work) const {
    return work.request->cancelled.load() || work.epoch != ports_.at(port).epoch_;
}
bool Runtime::control_precedes(std::size_t port, const Transmission& work) const {
    const auto kOther = (port + 1) % ports_.size();
    const auto kOtherWork = waiting_.at(kOther);
    return kOtherWork && kOtherWork->options.priority == TransmitClass::kControl &&
           (work.options.priority == TransmitClass::kData ||
            deadline(*kOtherWork) < deadline(work));
}
std::optional<BusResult> Runtime::waiting_result(std::size_t port, const Transmission& work) const {
    const bool kCancelled = waiting_cancelled(port, work);
    const bool kZero = work.options.access_timeout_ms == 0 || work.options.overall_timeout_ms == 0;
    const bool kExpired = now() >= deadline(work) && (pending_ || !kZero);
    if (!kCancelled && !kExpired) {
        return std::nullopt;
    }
    const auto kTimeout = kZero ? BusResult::kConfirmationTimeout : BusResult::kTimeout;
    return kCancelled ? BusResult::kCancelled : kTimeout;
}
void Runtime::schedule() {
    expire_waiting();
    if (pending_) {
        return;
    }

    for (std::size_t count = 0; count < ports_.size(); ++count) {
        const auto kIndex = (next_port_ + count) % ports_.size();
        const auto kWaiting = waiting_.at(kIndex);
        if (!kWaiting) {
            continue;
        }
        const auto& work = *kWaiting;
        if (waiting_cancelled(kIndex, work)) {
            auto* request = work.request;
            waiting_.at(kIndex).reset();
            answer(ports_.at(kIndex), *request, BusResult::kCancelled);
            continue;
        }
        if (faulted_) {
            fault(fault_result_);
            return;
        }
        if (control_precedes(kIndex, work)) {
            continue;
        }
        submit(kIndex);
        next_port_ = (kIndex + 1) % ports_.size();
        return;
    }
}
void Runtime::expire_waiting() {
    for (std::size_t index = 0; index < waiting_.size(); ++index) {
        const auto kWork = waiting_.at(index);
        if (!kWork) {
            continue;
        }
        const auto kResult = waiting_result(index, *kWork);
        if (!kResult) {
            continue;
        }
        auto* request = kWork->request;
        waiting_.at(index).reset();
        answer(ports_.at(index), *request, *kResult);
    }
}
void Runtime::submit(std::size_t port) {
    const auto kWaiting = waiting_.at(port);
    if (!kWaiting) {
        return;
    }
    auto work = *kWaiting;
    waiting_.at(port).reset();
    auto& endpoint = ports_.at(port);
    if (work.options.deadline_us && now() >= *work.options.deadline_us) {
        answer(endpoint, *work.request, BusResult::kTimeout);
        return;
    }
    if (work.options.overall_timeout_ms) {
        const auto kSpent = now() - work.admitted_us;
        const auto kBudget = std::uint64_t{*work.options.overall_timeout_ms} * kMicrosPerMs;
        if (kSpent >= kBudget && kBudget != 0) {
            answer(endpoint, *work.request, BusResult::kTimeout);
            return;
        }
        work.options.overall_timeout_ms = static_cast<std::uint32_t>(
            (kBudget - std::min(kSpent, kBudget) + kMicrosPerMs - 1) / kMicrosPerMs);
    }
    endpoint.status_.transmit_completed_us = 0;
    endpoint.status_.transmit_fault = false;
    const auto kResult = physical_->submit_transmit(work.frame, work.options);
    if (kResult != BusResult::kOk) {
        answer(endpoint, *work.request, kResult);
        return;
    }
    endpoint.status_.transmit_pending = true;
    pending_ = Pending{.port = port, .work = work};

    poll_transmit();
}
}
