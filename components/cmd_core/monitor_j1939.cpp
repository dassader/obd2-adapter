#include "can_core/bus.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_receive.hpp"
#include "cmd_core/j1939_tp_text.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/passive_assembly.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "monitor_internal.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd::monitor {
namespace {}
void CanMonitor::initialize_j1939(const MonitorPresetPreview& committed) {

    j1939_ = committed.protocol.preset.j1939_protocol && !request_.force_iso;
    assembly_.ignore_address_extension(request_.force_iso &&
                                       committed.protocol.preset.j1939_protocol);
    if (!j1939_) {
        return;
    }
    if (external_j1939_filters_ != nullptr) {
        j1939_filters_ = external_j1939_filters_;
    } else if (request_.mode == MonitorMode::kFiltered && !state_->pgn_filters.empty()) {
        j1939_filters_ = &state_->pgn_filters;
    } else {
        j1939_filters_ = nullptr;
    }
    if (!j1939_receiver_) {
        j1939_receiver_.emplace(
            j1939_local_address(*state_),
            j1939::ResponseReceiver::Options{
                .timing = state_->j1939_receive_timing.value_or(j1939::ReceiveTiming{}),
                .passive = true},
            state_->receive_allocate);
    }
    reset_j1939_filter_contexts();
}
void CanMonitor::reset_j1939_filter_contexts() {
    if (!j1939_) {
        return;
    }

    state_->pgn_filters.reset_transport_contexts();
    if (j1939_filters_ != nullptr && j1939_filters_ != &state_->pgn_filters) {
        j1939_filters_->reset_transport_contexts();
    }
}
bool CanMonitor::j1939_classified(const can::Frame& frame) const {
    return j1939_ && (request_.mode != MonitorMode::kFiltered ||
                      is_j1939_frame(*state_, frame, j1939_filters_));
}
bool CanMonitor::standard_j1939_receive_allowed(const can::Frame& frame) const {

    if (frame.remote && state_->can_auto_format && !state_->presentation.headers) {
        return false;
    }
    return !j1939_pgn_only_ && accepts_hardware_filter(*state_, frame) &&
           accepts_addressed_frame(*state_, frame) && matches_transmitter(*state_, frame);
}
bool CanMonitor::filtered_j1939_receive_allowed(const can::Frame& frame) const {
    if (!frame.extended) {
        return standard_j1939_receive_allowed(frame);
    }
    if (frame.remote) {
        return false;
    }

    return accepts_hardware_filter(*state_, frame) && accepts_addressed_frame(*state_, frame) &&
           matches_transmitter(*state_, frame);
}
bool CanMonitor::j1939_receive_allowed(const can::Frame& frame) const {
    if (!receive_id_width_allows(*state_, frame)) {
        return false;
    }
    switch (request_.mode) {
    case MonitorMode::kFiltered:
        return filtered_j1939_receive_allowed(frame);
    case MonitorMode::kReceiver:
        return matches_receiver_address(frame, request_.address) &&
               visible_monitor_preserving_hardware(*state_, frame);
    case MonitorMode::kTransmitter:
        return matches_transmitter_address(frame, request_.address) &&
               visible_monitor_preserving_hardware(*state_, frame);
    case MonitorMode::kAll:
    default:
        return request_.force_iso ? visible_monitor_overriding_hardware(*state_, frame)
                                  : visible_monitor_preserving_hardware(*state_, frame);
    }
}
bool CanMonitor::j1939_display_allowed(const can::Frame& frame) const {

    return request_.mode != MonitorMode::kFiltered || !state_->block_filters.matches(frame);
}
J1939Observation CanMonitor::route_j1939_continuation(const can::Frame& frame,
                                                      std::uint64_t arrival_us) {
    J1939Observation observation;
    if (j1939_receiver_) {
        observation.event = j1939_receiver_->observe_existing(frame, arrival_us);
    }
    if (j1939_filters_ != nullptr) {
        observation.filter_match = j1939_filters_->matches(frame);
    }
    return observation;
}
J1939Observation CanMonitor::route_j1939_start(const can::Frame& frame, std::uint64_t arrival_us,
                                               bool announcement) {
    J1939Observation observation;
    if (j1939_filters_ != nullptr) {
        observation.filter_match = j1939_filters_->matches(frame);
    }
    if (announcement && observation.filter_match && j1939_receiver_) {
        observation.event = j1939_receiver_->observe(frame, arrival_us);
    }
    return observation;
}
J1939Observation CanMonitor::route_j1939(const can::Frame& frame, std::uint64_t arrival_us) {
    J1939Observation observation;
    if (!frame.extended) {

        observation.filter_match = true;
        return observation;
    }
    const bool kTp = j1939::is_tp_frame(frame);
    const auto kControl = j1939::decode_control(frame);
    const bool kAnnouncement = kControl && (kControl->control == j1939::Control::kBam ||
                                            kControl->control == j1939::Control::kRts);
    return kTp && !kAnnouncement ? route_j1939_continuation(frame, arrival_us)
                                 : route_j1939_start(frame, arrival_us, kAnnouncement);
}
}
