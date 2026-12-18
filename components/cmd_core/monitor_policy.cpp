#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/j1939_request.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "monitor_internal.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd::monitor {
namespace {
constexpr unsigned int kAddressShift = 8;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint32_t kStandardReceiverMask = 0x07;
}
std::uint64_t arrival_timestamp_us(const can::Frame& frame, const can::Clock* clock) {
    if (frame.received_us != 0) {
        return frame.received_us;
    }
    return clock != nullptr ? clock->now_us() : 0;
}
std::uint8_t j1939_local_address(const State& state) {
    const auto kLow24 = j1939::request_header_low24(
        state.transmit.low24,
        state.tester_address_set ? std::optional{state.tester_address} : std::nullopt);
    return static_cast<std::uint8_t>(kLow24 & kByteMask);
}
bool matches_receiver_address(const can::Frame& frame, std::uint8_t address) {
    const auto kMask = frame.extended ? kByteMask : kStandardReceiverMask;
    return ((frame.id >> kAddressShift) & kMask) == (address & kMask);
}
bool matches_transmitter_address(const can::Frame& frame, std::uint8_t address) {
    return (frame.id & kByteMask) == address;
}
std::optional<MonitorPresetPreview> preview_monitor_preset(const State& state,
                                                           std::uint32_t clock_hz) {
    const auto kPreview = preview_user_selection(state, clock_hz);
    if (!kPreview) {
        return std::nullopt;
    }
    const bool kPendingUser = state.user_profile_dirty && state.protocol &&
                              (state.protocol->preset.id == NativePreset::kUser1 ||
                               state.protocol->preset.id == NativePreset::kUser2);
    return MonitorPresetPreview{.protocol = *kPreview, .pending_user = kPendingUser};
}
bool preview_receive_policy_ready(const State& state, const MonitorPresetPreview& preview) {
    if (hardware_filter_manual(state.hardware_filter) &&
        !hardware_filter_complete(state.hardware_filter)) {
        return false;
    }
    if (state.pass_filters_ready || !state.pass_filters.empty() ||
        hardware_filter_complete(state.hardware_filter)) {
        return true;
    }
    if (!preview.pending_user) {
        return explicit_receive_policy_ready(state);
    }
    return pending_receive_policy_ready(state, preview);
}
bool pending_receive_policy_ready(const State& state, const MonitorPresetPreview& preview) {
    const bool kAutomaticFlow =
        state.automatic_filtering || state.automatic_flow_filter.has_value();
    if (preview.protocol.preset.transport == CanTransport::kIsoTp) {

        return kAutomaticFlow || state.flow_filters_ready;
    }

    return (state.automatic_filtering && !preview.protocol.preset.j1939_protocol) ||
           (!kAutomaticFlow && state.flow_filters_ready);
}
bool monitoring_supported(const State& state, const MonitorRequest& request,
                          const MonitorPresetPreview& preview) {
    if (!state.protocol || !preview.protocol.timing_configured) {
        return false;
    }
    if (request.mode == MonitorMode::kFiltered) {

        return preview.protocol.preset.transport == CanTransport::kRaw ||
               preview_receive_policy_ready(state, preview);
    }
    return true;
}
bool monitor_profile_supported(const State& state, const MonitorRequest& request,
                               const MonitorPresetPreview& preview, bool clock_available) {
    if (!monitoring_supported(state, request, preview)) {
        return false;
    }
    if (request.mode == MonitorMode::kFiltered && !preview.protocol.preset.j1939_protocol &&
        !preview_receive_policy_ready(state, preview)) {
        return false;
    }
    if (state.receive_segmentation && !clock_available) {
        return false;
    }
    return true;
}
bool monitor_entry_ready(const State& state, const MonitorRequest& request,
                         const OperationContext& context) {
    if (context.bus == nullptr || context.control == nullptr) {
        return false;
    }
    const auto kPreview = preview_monitor_preset(state, context.bus->clock_hz());
    return kPreview &&
           monitor_profile_supported(state, request, *kPreview, context.clock != nullptr);
}
std::optional<MonitorPresetPreview> CanMonitor::commit_selection() {
    if (!refresh_user_selection(*state_, bus_->clock_hz())) {
        return std::nullopt;
    }
    auto committed = preview_monitor_preset(*state_, bus_->clock_hz());
    if (!committed ||
        !monitor_profile_supported(*state_, request_, *committed, clock_ != nullptr)) {
        return std::nullopt;
    }
    return committed;
}
bool CanMonitor::uses_iso_extension() const {
    return uses_address_extension(state_->addressing) &&
           !(request_.force_iso && state_->protocol && state_->protocol->preset.j1939_protocol);
}
can::BusOptions CanMonitor::monitor_options(const SelectedProtocol& protocol) const {
    auto options = protocol.options;
    options.listen_only = state_->silent_monitoring;
    if (request_.mode == MonitorMode::kAll && request_.force_iso) {
        options.acceptance.reset();

        options.receive_id_width = can::ReceiveIdWidth::kBoth;
    } else {
        options = with_hardware_acceptance(state_->hardware_filter,
                                           protocol.preset.receive_id_width, options);
    }
    return options;
}
Execution CanMonitor::run(std::optional<std::uint16_t> maximum) {
    if (!state_->protocol || bus_->close() != can::BusResult::kOk) {
        return error(*replies_, "CAN ERROR");
    }
    const auto kCommitted = commit_selection();
    if (!kCommitted) {
        return error(*replies_, "?");
    }
    initialize_j1939(*kCommitted);
    const auto kProtocol = state_->protocol;
    if (!kProtocol) {
        return error(*replies_, "?");
    }
    if (bus_->open(monitor_options(*kProtocol)) != can::BusResult::kOk) {
        return finish(MonitorEnd::kFailure);
    }
    bus_->discard_received();
    return finish(receive(maximum));
}
bool CanMonitor::visible(const can::Frame& frame) const {
    switch (request_.mode) {
    case MonitorMode::kFiltered:

        return !automatic_raw_pass_enabled(*state_) && visible_monitor_frame(*state_, frame);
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
bool CanMonitor::iso_classified(const can::Frame& frame) const {
    if (request_.force_iso) {
        return true;
    }
    if (request_.mode == MonitorMode::kFiltered) {
        return is_isotp_frame(*state_, frame);
    }

    return state_->protocol && state_->protocol->preset.transport == CanTransport::kIsoTp;
}
bool CanMonitor::assembling(const can::Frame& frame) const {
    return state_->receive_segmentation && !frame.remote && iso_classified(frame);
}
}
