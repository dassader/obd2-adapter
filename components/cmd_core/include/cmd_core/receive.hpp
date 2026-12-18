#ifndef OBD2_CMD_CORE_RECEIVE_HPP
#define OBD2_CMD_CORE_RECEIVE_HPP
#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/state.hpp"

#include <cstdint>
#include <limits>
#include <optional>
namespace obd2::cmd {

[[nodiscard]] inline bool functional_obd_first_frame(const State& state, const can::Frame& frame) {
    constexpr std::uint32_t kFunctionalStandard = 0x7DF;
    constexpr std::uint32_t kFunctionalExtended = 0x00DB3300;
    constexpr std::uint32_t kFunctionalMask = 0x03FFFF00;
    constexpr std::uint8_t kTypeMask = 0xF0;
    constexpr std::uint8_t kFirstType = 0x10;
    return state.addressing.format == AddressFormat::kNormal && can::valid_frame(frame) &&
           !frame.remote && frame.dlc != 0 && (frame.data.front() & kTypeMask) == kFirstType &&
           (frame.extended ? (frame.id & kFunctionalMask) == kFunctionalExtended
                           : frame.id == kFunctionalStandard);
}

[[nodiscard]] inline bool is_isotp_frame(const State& state, const can::Frame& frame) {
    return state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp &&
           ((state.automatic_flow_filter && frame.extended == state.protocol->preset.extended &&
             matches_filter(*state.automatic_flow_filter, frame)) ||
            state.flow_filters.matches(frame));
}

[[nodiscard]] inline bool is_j1939_frame(const State& state, const can::Frame& frame,
                                         const j1939::PgnFilterBank* generated) {
    const auto& bank = generated == nullptr ? state.pgn_filters : *generated;
    return state.automatic_filtering || (state.pgn_flow_classification && bank.classifies(frame)) ||
           state.flow_filters.matches(frame);
}

[[nodiscard]] inline bool receive_id_width_allows(const State& state, const can::Frame& frame) {
    return !state.protocol ||
           can::receive_id_allows(state.protocol->preset.receive_id_width, frame.extended);
}

[[nodiscard]] inline bool stma_receive_width_supported(const State& state) {
    return state.protocol && state.protocol->preset.receive_id_width == can::ReceiveIdWidth::kBoth;
}

[[nodiscard]] inline bool matches_transmitter(const State& state, const can::Frame& frame) {
    constexpr auto kTransmitterMask = std::numeric_limits<std::uint8_t>::max();
    return !state.transmitter_filter || (frame.id & kTransmitterMask) == *state.transmitter_filter;
}

[[nodiscard]] inline bool accepts_hardware_filter(const State& state, const can::Frame& frame) {
    return !hardware_filter_manual(state.hardware_filter) ||
           (hardware_filter_complete(state.hardware_filter) &&
            hardware_filter_accepts(state.hardware_filter, frame));
}

[[nodiscard]] inline bool automatic_raw_pass_enabled(const State& state) {
    return state.protocol && state.protocol->preset.transport == CanTransport::kRaw &&
           !state.protocol->preset.j1939_protocol && state.automatic_filtering &&
           !state.pass_filters_ready && state.pass_filters.empty();
}
[[nodiscard]] inline bool explicit_receive_policy_ready(const State& state) {
    if (hardware_filter_manual(state.hardware_filter) &&
        !hardware_filter_complete(state.hardware_filter)) {
        return false;
    }
    if (state.pass_filters_ready || !state.pass_filters.empty() ||
        hardware_filter_complete(state.hardware_filter) || automatic_raw_pass_enabled(state)) {
        return true;
    }
    return state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp &&
           (state.automatic_flow_filter.has_value() || state.flow_filters_ready);
}

[[nodiscard]] inline bool matches_paired_receive_address(const State& state,
                                                         const can::Frame& frame) {
    if (state.addressing.format != AddressFormat::kExtended || frame.remote || frame.dlc == 0) {
        return false;
    }
    const auto kMatch =
        state.flow_pairs.find(frame, std::optional<std::uint8_t>{frame.data.front()});
    return kMatch.transmit.has_value() || kMatch.ambiguous;
}
[[nodiscard]] inline bool accepts_extended_frame(const State& state, const can::Frame& frame) {
    if (frame.remote || frame.dlc == 0) {
        return false;
    }
    if (state.receive_address_override) {

        return frame.data.front() == *state.receive_address_override;
    }
    if (matches_paired_receive_address(state, frame)) {
        return true;
    }
    return frame.data.front() == state.tester_address;
}
[[nodiscard]] inline bool accepts_addressed_frame(const State& state, const can::Frame& frame) {

    if (state.protocol && state.protocol->preset.j1939_protocol) {
        return true;
    }
    switch (state.addressing.format) {
    case AddressFormat::kNormal:
        return true;
    case AddressFormat::kExtended:
        return accepts_extended_frame(state, frame);
    case AddressFormat::kMixed:
    default:

        return !frame.remote && frame.dlc != 0 && frame.data.front() == state.addressing.target;
    }
}
[[nodiscard]] inline bool passes_programmed_pass_filters(const State& state,
                                                         const can::Frame& frame) {
    if (automatic_raw_pass_enabled(state)) {
        return can::valid_frame(frame);
    }
    if (!state.pass_filters_ready && hardware_filter_complete(state.hardware_filter) &&
        state.pass_filters.empty()) {
        return true;
    }
    return state.pass_filters.matches(frame);
}
[[nodiscard]] inline bool passes_receive_filters(const State& state, const can::Frame& frame) {
    return receive_id_width_allows(state, frame) && accepts_hardware_filter(state, frame) &&
           accepts_addressed_frame(state, frame) && matches_transmitter(state, frame) &&
           passes_programmed_pass_filters(state, frame) && !state.block_filters.matches(frame);
}
[[nodiscard]] inline bool visible_monitor_frame(const State& state, const can::Frame& frame) {
    return receive_id_width_allows(state, frame) && accepts_hardware_filter(state, frame) &&
           accepts_addressed_frame(state, frame) && matches_transmitter(state, frame) &&
           !state.block_filters.matches(frame) &&
           (is_isotp_frame(state, frame) || passes_programmed_pass_filters(state, frame)) &&
           (!frame.remote || !state.can_auto_format || state.presentation.headers);
}

[[nodiscard]] inline bool visible_monitor_preserving_hardware(const State& state,
                                                              const can::Frame& frame) {
    return receive_id_width_allows(state, frame) && accepts_hardware_filter(state, frame) &&
           accepts_addressed_frame(state, frame) && matches_transmitter(state, frame) &&
           (!frame.remote || !state.can_auto_format || state.presentation.headers);
}
[[nodiscard]] inline bool visible_monitor_overriding_hardware(const State& state,
                                                              const can::Frame& frame) {

    return accepts_addressed_frame(state, frame) && matches_transmitter(state, frame) &&
           (!frame.remote || !state.can_auto_format || state.presentation.headers);
}

[[nodiscard]] inline bool passes_segmented_flow_filters(const State& state,
                                                        const can::Frame& frame) {
    return receive_id_width_allows(state, frame) && accepts_hardware_filter(state, frame) &&
           accepts_addressed_frame(state, frame) && matches_transmitter(state, frame) &&
           is_isotp_frame(state, frame);
}

[[nodiscard]] inline bool visible_raw_frame(const State& state, const can::Frame& frame) {
    return passes_receive_filters(state, frame) &&
           (!frame.remote || !state.can_auto_format || state.presentation.headers);
}
}
#endif
