#include "bus_manager/can_session.hpp"

#include "can_core/bus.hpp"
#include "can_core/cancellation.hpp"

#include <cstdint>
#include <optional>

namespace obd2::bus {
using can::BusResult;
unsigned CanSession::physical_count() const {
    return ports_.size();
}
BusResult CanSession::select_physical(unsigned index, can::PhysicalSelection selection) {
    if (index == 0 || index > ports_.size()) {
        return BusResult::kInvalid;
    }
    const auto kNext = index - 1U;
    if (active_ != nullptr && (selection == can::PhysicalSelection::kIdleOnly ||
                               active_->status().value_or(can::BusStatus{}).transmit_pending)) {
        return BusResult::kBusy;
    }
    if (active_ != ports_[kNext].driver && ports_[kNext].claimed.test()) {
        return BusResult::kBusy;
    }
    if (active_ != nullptr && close() != BusResult::kOk) {
        return BusResult::kFailure;
    }
    selected_ = kNext;
    return BusResult::kOk;
}
std::uint32_t CanSession::clock_hz() const {
    return ports_.empty() ? 0 : ports_[selected_].driver->clock_hz();
}
BusResult CanSession::open(const can::BusOptions& options) {
    if (ports_.empty()) {
        return BusResult::kInvalid;
    }
    auto& port = ports_[selected_];
    if (port.claimed.test_and_set()) {
        return BusResult::kBusy;
    }
    active_ = port.driver;
    const auto kResult = active_->open(options);
    if (kResult != BusResult::kOk && close() != BusResult::kOk) {
        return BusResult::kFailure;
    }
    return kResult;
}
BusResult CanSession::close() {
    if (active_ == nullptr) {
        return BusResult::kOk;
    }
    const auto kResult = active_->close();
    if (kResult == BusResult::kOk) {
        active_ = nullptr;
        ports_[selected_].claimed.clear();
    }
    return kResult;
}
bool CanSession::is_open() const {
    return active_ != nullptr && active_->is_open();
}
BusResult CanSession::send(const can::Frame& frame, std::uint32_t timeout, bool confirm,
                           can::Cancellation* cancel) {
    return active_ == nullptr ? BusResult::kClosed : active_->send(frame, timeout, confirm, cancel);
}
BusResult CanSession::send_with_options(const can::Frame& frame, can::TransmitOptions options,
                                        can::Cancellation* cancel) {
    return active_ == nullptr ? BusResult::kClosed
                              : active_->send_with_options(frame, options, cancel);
}
BusResult CanSession::submit_transmit(const can::Frame& frame, can::TransmitOptions options) {
    return active_ == nullptr ? BusResult::kClosed : active_->submit_transmit(frame, options);
}
std::optional<BusResult> CanSession::poll_transmit(bool abort) {
    return active_ == nullptr ? BusResult::kClosed : active_->poll_transmit(abort);
}
BusResult CanSession::abort_transmit() {
    return active_ == nullptr ? BusResult::kOk : active_->abort_transmit();
}
BusResult CanSession::receive(can::Frame& frame, std::uint32_t timeout, can::Cancellation* cancel) {
    return active_ == nullptr ? BusResult::kClosed : active_->receive(frame, timeout, cancel);
}
std::uint32_t CanSession::receive_timeout_quantum_us() const {
    return ports_.empty() ? Bus::receive_timeout_quantum_us()
                          : ports_[selected_].driver->receive_timeout_quantum_us();
}
std::optional<can::BusStatus> CanSession::status() const {
    return active_ == nullptr ? std::nullopt : active_->status();
}
void CanSession::discard_received() {
    if (active_ != nullptr) {
        active_->discard_received();
    }
}
void CanSession::poll() {
    if (active_ != nullptr) {
        active_->poll();
    }
}
}
