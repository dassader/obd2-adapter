#include "can_core/bus.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/periodic_service.hpp"
#include "segmented_j1939.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
std::optional<std::uint64_t> PeriodicService::j1939_deadline() const {
    if (!j1939_) {
        return std::nullopt;
    }
    if (j1939_->state() == j1939::TransmitState::kAborted) {
        return clock_->now_us();
    }
    return j1939_->state() == j1939::TransmitState::kReady ? std::optional{j1939_->ready_at()}
                                                           : j1939_->next_deadline_us();
}
bool PeriodicService::progress_j1939() {
    if (!j1939_) {
        return false;
    }
    if (j1939_->state() != j1939::TransmitState::kReady) {
        return settle_j1939();
    }
    const auto kFrame = j1939_->prepare(clock_->now_us());
    if (kFrame) {
        if (!submit(*kFrame, j1939::kDefaultTrTimeoutMs)) {
            finish_transfer();
            return false;
        }
        if (j1939_) {
            j1939_->confirmed(completed_us_, completion_exact_);
        }
    }
    return settle_j1939();
}
bool PeriodicService::settle_j1939() {
    if (j1939_ && j1939_->state() == j1939::TransmitState::kComplete) {
        finish_transfer();
        return true;
    }
    if (j1939_ && j1939_->state() == j1939::TransmitState::kAborted) {
        if (const auto kAbort = j1939_->take_abort_frame()) {
            static_cast<void>(submit(*kAbort, j1939::kDefaultTrTimeoutMs));
        }
        finish_transfer();
    }
    return false;
}
void PeriodicService::accept_j1939_control(j1939::Transmitter& transmitter, const can::Frame& frame,
                                           const std::optional<j1939::ControlFrame>& control,
                                           bool owned) const {
    const auto kArrival = frame.received_us == 0 ? clock_->now_us() : frame.received_us;
    if (owned && control && j1939_transmit_accepts(*state_, frame)) {
        transmitter.accept_control(*control, kArrival);
    }
    transmitter.expire(kArrival);
}
bool PeriodicService::observe_j1939(can::BusResult result, const can::Frame& frame,
                                    const PeriodicJob& job) {
    if (!j1939_ || !job.definition.transfer || !job.definition.transfer->j1939) {
        return false;
    }
    const auto kControl = j1939::decode_control(frame);
    const bool kOwned = result == can::BusResult::kOk && kControl &&
                        j1939_control_matches(*job.definition.transfer->j1939, *kControl);
    if (result == can::BusResult::kOk) {
        accept_j1939_control(*j1939_, frame, kControl, kOwned);
    } else if (result == can::BusResult::kTimeout) {
        j1939_->expire(clock_->now_us());
    } else {
        cancel_transfer();
        return false;
    }

    if (j1939_->state() == j1939::TransmitState::kComplete) {
        finish_transfer();
    }
    return kOwned;
}
}
