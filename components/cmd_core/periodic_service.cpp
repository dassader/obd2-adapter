#include "cmd_core/periodic_service.hpp"

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "segmented_iso.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::cmd {
namespace {
CanAddressing current_addressing(const PeriodicDefinition& definition, const State& state) {
    if (definition.format.j1939_protocol) {
        return {};
    }
    if (!definition.input && definition.transfer) {
        return definition.transfer->addressing;
    }
    auto addressing = state.addressing;
    if (definition.input) {
        addressing.target = definition.input->target;
    }
    return addressing;
}
can::Frame current_input(const PeriodicInput& input, const ProtocolPreset& format,
                         const CanAddressing& addressing) {
    auto frame = input.frame;
    if (frame.extended && input.generate_pci && format.transport == CanTransport::kIsoTp &&
        addressing.format == AddressFormat::kMixed) {
        frame.id = mixed_transmit_identifier(frame.id);
    }
    return frame;
}
}
void PeriodicService::attach(const State& state, PeriodicMessages& messages, can::Bus& bus,
                             can::Clock& clock) {
    state_ = &state;
    messages_ = &messages;
    bus_ = &bus;
    clock_ = &clock;
}

void PeriodicService::validate_active(OperationControl* control) {
    if (active_ && (active_job() == nullptr || bus_ == nullptr || !bus_->is_open() ||
                    (control != nullptr && control->stop_requested()))) {
        cancel_transfer();
    }
}

bool PeriodicService::available(bool monitoring) const {
    if (manual_transmit_ || !policy_ || state_ == nullptr || messages_ == nullptr ||
        bus_ == nullptr || clock_ == nullptr || messages_->empty() || !state_->protocol ||
        !bus_->is_open() || !bus_->periodic_allowed() || !effective_transmit_timeout_ms(*state_)) {
        return false;
    }

    if (state_->protocol->options.listen_only || (monitoring && state_->silent_monitoring)) {
        return false;
    }

    return true;
}
bool PeriodicService::bus_ready() {
    const auto kStatus = bus_->status();
    if (!kStatus || kStatus->bus_off || kStatus->transmit_pending) {
        if (kStatus && kStatus->bus_off) {
            cancel_transfer();
        }
        return false;
    }
    return true;
}
std::size_t PeriodicService::poll(bool monitoring, OperationControl* control) {
    submitted_ = 0;
    attempted_ = false;
    validate_active(control);
    const auto* const kPolicy = configured_policy();
    if (!available(monitoring) || kPolicy == nullptr) {
        return 0;
    }
    if (control != nullptr && control->stop_requested()) {
        return 0;
    }

    if (!bus_ready()) {
        return 0;
    }
    control_ = control;
    if (active_) {
        static_cast<void>(progress());
    } else {
        static_cast<void>(messages_->poll(clock_->now_us(), true, *kPolicy, *this));
    }
    control_ = nullptr;
    return submitted_;
}

std::optional<std::uint64_t> PeriodicService::next_deadline_us(bool monitoring) const {
    if (!available(monitoring)) {
        return std::nullopt;
    }
    const auto kStatus = bus_->status();
    if (!kStatus || kStatus->bus_off || kStatus->transmit_pending) {
        return std::nullopt;
    }
    if (active_ && active_job() != nullptr) {
        if (j1939_) {
            return j1939_deadline();
        }
        if (active_->iso) {
            return active_->iso->flow_deadline().value_or(active_->iso->ready_at());
        }
        return active_->ready_at_us;
    }
    return messages_->next_deadline_us();
}

bool PeriodicService::send(const PeriodicJob& job) {
    attempted_ = true;
    if (job.definition.transfer) {
        if (job.definition.transfer->iso) {
            return start_iso(job, job.definition.transfer->payload);
        }
        active_ = ActiveTransfer{.handle = job.handle,
                                 .registration = job.registration,
                                 .addressing = current_addressing(job.definition, *state_)};
        if (job.definition.transfer->j1939) {
            j1939_.emplace(job.definition.transfer->payload, *job.definition.transfer->j1939);
        }
        return progress();
    }
    return send_single(job);
}
bool PeriodicService::start_iso(const PeriodicJob& job, std::span<const std::uint8_t> payload) {
    auto options = job.definition.transfer ? job.definition.transfer->iso : std::nullopt;
    if (job.definition.input) {
        const auto kFrame = current_input(*job.definition.input, job.definition.format,
                                          current_addressing(job.definition, *state_));
        const RequestView kRequest{.id = kFrame.id,
                                   .extended = kFrame.extended,
                                   .hex_data = {},
                                   .response_count = std::nullopt};
        options = segmented_iso_options(kRequest, *state_, job.definition.format,
                                        current_addressing(job.definition, *state_));
    }
    if (!options) {
        return false;
    }
    active_ = ActiveTransfer{.handle = job.handle, .registration = job.registration};
    active_->iso.emplace(payload, *options);
    active_->flow_control = options->flow_control;
    return progress();
}
bool PeriodicService::send_single(const PeriodicJob& job) {
    if (!job.definition.input) {
        return submit(job.definition.frame);
    }
    const auto kInput = current_input(*job.definition.input, job.definition.format,
                                      current_addressing(job.definition, *state_));
    const auto kFrame =
        addressed_request(kInput, current_addressing(job.definition, *state_),
                          job.definition.input->generate_pci, job.definition.format.variable_dlc);
    if (kFrame) {
        return submit(*kFrame);
    }
    if (job.definition.input->generate_pci && state_->transmit_segmentation) {
        const auto& payload = job.definition.input->frame;
        return start_iso(job, std::span{payload.data}.first(payload.dlc));
    }
    return false;
}
bool PeriodicService::submit(const can::Frame& frame,
                             std::optional<std::uint32_t> timeout_limit_ms) {
    attempted_ = true;

    const auto kStatus = bus_->status();
    if (!bus_->is_open() || !kStatus || kStatus->bus_off || kStatus->transmit_pending ||
        (control_ != nullptr && control_->stop_requested())) {
        return false;
    }

    const auto kTimeout = effective_transmit_timeout_ms(*state_);
    if (!kTimeout) {
        return false;
    }

    const auto kQueuedAt = clock_->now_us();
    if (bus_->send_with_options(
            frame, {.access_timeout_ms = *kTimeout, .overall_timeout_ms = timeout_limit_ms},
            control_) != can::BusResult::kOk) {
        return false;
    }
    ++submitted_;
    const auto kAfter = bus_->status();
    const bool kOwned = kAfter && !kAfter->transmit_pending &&
                        kAfter->transmit_completed_us > kStatus->transmit_completed_us &&
                        kAfter->transmit_completed_us >= kQueuedAt;
    completed_us_ = kOwned ? kAfter->transmit_completed_us : clock_->now_us();
    completion_exact_ = kOwned && kAfter->transmit_completed_is_exact;
    return true;
}

std::optional<std::uint64_t> PeriodicService::service_time_us() const {
    return clock_ == nullptr ? std::nullopt : std::optional{clock_->now_us()};
}
}
