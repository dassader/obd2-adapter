#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/transmitter.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
namespace obd2::cmd {
namespace {
std::uint64_t after(std::uint64_t now, std::uint32_t delay) {
    return now + std::min<std::uint64_t>(delay, std::numeric_limits<std::uint64_t>::max() - now);
}
bool owns_iso_flow(can::BusResult result, const isotp::Address& route, const can::Frame& frame) {
    const auto kOffset = static_cast<std::size_t>(route.extension.has_value());
    constexpr std::uint8_t kFlowMask = 0xF0;
    constexpr std::uint8_t kFlowType = 0x30;
    return result == can::BusResult::kOk && isotp::matches_address(route, frame) &&
           frame.dlc > kOffset && (frame.data.at(kOffset) & kFlowMask) == kFlowType;
}
bool accepts_iso_flow(const State& state, const can::Frame& frame) {
    return can::valid_frame(frame) && receive_id_width_allows(state, frame) &&
           accepts_hardware_filter(state, frame) && matches_transmitter(state, frame) &&
           !state.block_filters.matches(frame);
}

}
const PeriodicJob* PeriodicService::active_job() const {
    if (!active_ || messages_ == nullptr) {
        return nullptr;
    }
    const auto* const kJob = messages_->find(active_->handle);
    return kJob != nullptr && kJob->registration == active_->registration ? kJob : nullptr;
}
void PeriodicService::finish_transfer() {
    if (active_ && messages_ != nullptr && clock_ != nullptr && policy_) {
        static_cast<void>(messages_->reschedule(active_->handle, active_->registration, *policy_,
                                                clock_->now_us()));
    }
    active_.reset();
    j1939_.reset();
}
void PeriodicService::cancel_transfer() {
    finish_transfer();
}
void PeriodicService::begin_manual_transmit() {
    if (j1939_) {
        j1939_->cancel();
        if (const auto kAbort = j1939_->take_abort_frame()) {
            static_cast<void>(submit(*kAbort, j1939::kDefaultTrTimeoutMs));
        }
    }
    cancel_transfer();
    manual_transmit_ = true;
}
void PeriodicService::end_manual_transmit() {
    manual_transmit_ = false;
}
std::optional<can::Frame> PeriodicService::prepare_raw(const PeriodicJob& job) const {
    if (!active_ || !job.definition.transfer) {
        return std::nullopt;
    }
    const auto& transfer = *job.definition.transfer;
    const auto kCapacity = can::kMaximumDataLength -
                           static_cast<std::size_t>(uses_address_extension(active_->addressing));
    const auto kSize = std::min(kCapacity, transfer.payload.size() - active_->offset);
    can::Frame frame{.id = job.definition.frame.id,
                     .dlc = static_cast<std::uint8_t>(kSize),
                     .extended = job.definition.frame.extended};
    std::ranges::copy(transfer.payload.subspan(active_->offset, kSize), frame.data.begin());
    return addressed_request(frame, active_->addressing, false, job.definition.format.variable_dlc);
}
bool PeriodicService::transfer_ready() {
    if (!active_) {
        return false;
    }
    if (active_->iso) {
        if (active_->iso->state() == isotp::TransmitState::kAborted) {
            finish_transfer();
            return false;
        }
        if (active_->iso->state() != isotp::TransmitState::kReady ||
            clock_->now_us() < active_->iso->ready_at()) {
            return false;
        }
    } else if (clock_->now_us() < active_->ready_at_us) {
        return false;
    }
    return true;
}
bool PeriodicService::progress() {
    const auto* const kJob = active_job();
    if (!active_ || kJob == nullptr) {
        active_.reset();
        j1939_.reset();
        return false;
    }
    if (j1939_) {
        return progress_j1939();
    }
    if (!transfer_ready() || !active_) {
        return false;
    }
    const auto kFrame = active_->iso ? active_->iso->prepare(clock_->now_us()) : prepare_raw(*kJob);
    if (!kFrame || !submit(*kFrame)) {
        finish_transfer();
        return false;
    }
    return confirmed_piece(*kJob);
}
bool PeriodicService::confirmed_piece(const PeriodicJob& job) {
    if (!active_) {
        return false;
    }
    if (active_->iso) {
        active_->iso->confirmed(completed_us_, completion_exact_);
        if (active_->iso->state() != isotp::TransmitState::kComplete) {
            return false;
        }
    } else if (job.definition.transfer) {
        const auto& transfer = *job.definition.transfer;
        const auto kCapacity =
            can::kMaximumDataLength -
            static_cast<std::size_t>(uses_address_extension(active_->addressing));
        active_->offset += std::min(kCapacity, transfer.payload.size() - active_->offset);
        if (active_->offset < transfer.payload.size()) {
            active_->ready_at_us = after(completed_us_, transfer.separation_us);
            return false;
        }
    }
    finish_transfer();
    return true;
}
bool PeriodicService::observe_iso(can::BusResult result, const can::Frame& frame) {
    if (!active_ || !active_->iso || !active_->flow_control) {
        return false;
    }
    const auto& route = *active_->flow_control;
    const bool kOwned = owns_iso_flow(result, route, frame);

    if (result == can::BusResult::kTimeout) {
        active_->iso->expire(clock_->now_us());
    } else if (result == can::BusResult::kOk) {
        const auto kArrival = frame.received_us == 0 ? clock_->now_us() : frame.received_us;
        if (accepts_iso_flow(*state_, frame)) {
            active_->iso->accept_flow(frame, kArrival);
        }
        active_->iso->expire(kArrival);
    } else {
        cancel_transfer();
        return false;
    }
    if (active_->iso->state() == isotp::TransmitState::kAborted) {
        finish_transfer();
    }
    return kOwned;
}
bool PeriodicService::observe(can::BusResult result, const can::Frame& frame) {
    const auto* const kJob = active_job();
    if (!active_ || kJob == nullptr) {
        active_.reset();
        j1939_.reset();
        return false;
    }
    if (j1939_) {
        return observe_j1939(result, frame, *kJob);
    }
    return observe_iso(result, frame);
}
std::size_t PeriodicService::poll_idle() {
    auto sent = poll(false, nullptr);
    constexpr unsigned int kDrainLimit = 32;
    for (unsigned int index = 0; active_ && index < kDrainLimit; ++index) {
        can::Frame frame;
        const auto kRead = bus_->receive(frame, 0, nullptr);
        observe(kRead, frame);
        if (kRead != can::BusResult::kOk) {
            break;
        }
    }
    if (active_) {
        sent += poll(false, nullptr);
    }
    return sent;
}
}
