#include "transport_routes.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "segmented_iso.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::cmd {
namespace {
bool append_route(TransportRoutes& result, can::Route route) {
    const auto kExisting = std::span{result.routes}.first(result.count);
    if (std::ranges::find(kExisting, route) != kExisting.end()) {
        return true;
    }
    if (result.count == result.routes.size()) {
        result.complete = false;
        return false;
    }
    result.routes.at(result.count++) = route;
    return true;
}
std::optional<can::Route> exact_receive(const State& state, bool extended,
                                        std::optional<can::Route> proposed) {
    if (proposed) {
        return proposed;
    }
    const auto& hardware = state.hardware_filter;
    const auto kPattern = hardware.pattern & hardware.mask;
    const bool kExtended = extended || kPattern > can::kStandardIdMask;
    const auto kExactMask = kExtended ? can::kExtendedIdMask : can::kStandardIdMask;
    if (hardware_filter_complete(hardware) && hardware.mask == kExactMask) {
        return can::Route{.id = kPattern, .extended = kExtended};
    }
    return std::nullopt;
}
void append_receive(TransportRoutes& result, const State& state, const FlowControl& control,
                    can::Route receive) {
    append_route(result, receive);
    if (!state.protocol) {
        result.complete = false;
        return;
    }
    const can::Frame kFrame{.id = receive.id, .extended = receive.extended};
    const auto kReply = routed_flow_reply(
        control, kFrame, state.flow_pairs,
        {.variable_dlc = state.protocol->preset.variable_dlc, .address = std::nullopt});
    if (kReply.frame) {
        append_route(result, {.id = kReply.frame->id, .extended = kReply.frame->extended});
    }
}
void append_flow_routes(TransportRoutes& result, const State& state, const FlowControl& control,
                        const FlowPair* proposed) {
    if (control.header) {
        append_route(result, {.id = control.header->id, .extended = control.header->extended});
    }
    const auto kAddPair = [&result](const FlowPair& pair) {
        return append_route(result, {.id = pair.transmit.id, .extended = pair.transmit.extended}) &&
               append_route(result, {.id = pair.receive.id, .extended = pair.receive.extended});
    };
    if (!state.flow_pairs.visit(kAddPair)) {
        result.complete = false;
    }
    if (proposed != nullptr) {
        static_cast<void>(kAddPair(*proposed));
    }
}
}
TransportRoutes iso_routes(const State& state, RouteProposal proposal) {
    TransportRoutes result;
    if (!state.protocol || state.protocol->preset.transport != CanTransport::kIsoTp ||
        state.protocol->preset.j1939_protocol) {
        return result;
    }
    const bool kExtended = state.protocol->preset.extended;
    const auto kTx = proposal.request.value_or(
        can::Route{.id = transmit_identifier(state.transmit, kExtended)
                             .value_or(kExtended ? kDefaultExtendedHeader : kDefaultStandardHeader),
                   .extended = kExtended});
    append_route(result, kTx);
    const RequestView kRequest{
        .id = kTx.id, .extended = kTx.extended, .hex_data = "00", .response_count = std::nullopt};
    constexpr std::uint32_t kFunctionalReplyFirst = 0x7E8;
    constexpr std::uint32_t kFunctionalPeerCount = 8;
    if (!kTx.extended && kTx.id == kDefaultStandardHeader) {
        for (std::uint32_t peer = 0; peer < kFunctionalPeerCount; ++peer) {
            append_route(result, {.id = kFunctionalReplyFirst + peer});
            append_route(result, {.id = kFunctionalReplyFirst + peer - kFunctionalPeerCount});
        }
    } else if (const auto kOptions = segmented_iso_options(kRequest, state)) {
        append_route(
            result, {.id = kOptions->flow_control.id, .extended = kOptions->flow_control.extended});
    }
    const auto& control = proposal.control == nullptr ? state.flow_control : *proposal.control;
    if (const auto kReceive = exact_receive(state, kTx.extended, proposal.receive)) {
        append_receive(result, state, control, *kReceive);
    }
    append_flow_routes(result, state, control, proposal.pair);
    return result;
}
void synchronize_routes(const State& state, can::Bus* bus) {
    if (bus == nullptr || !bus->is_open()) {
        return;
    }
    const auto kRoutes = iso_routes(state);
    bus->allow_iso_sharing(kRoutes.complete && state.protocol &&
                           state.protocol->preset.transport == CanTransport::kIsoTp &&
                           !state.protocol->preset.j1939_protocol && state.can_auto_format);

    const auto kCount = kRoutes.complete ? kRoutes.count : 0;
    if (bus->configure_routes(std::span{kRoutes.routes}.first(kCount)) != can::BusResult::kOk) {
        bus->allow_iso_sharing(false);
    }
}
}
