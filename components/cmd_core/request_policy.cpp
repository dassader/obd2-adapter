#include "can_core/bus.hpp"
#include "can_responses.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_request.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_internal.hpp"
#include "request_sender.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd::request {
Execution error(Replies& replies, std::string_view text, bool started) {
    return {.kind = ReplyKind::kError,
            .delivered = started ? replies.line(text) : replies.write(ReplyKind::kError, text)};
}

Execution request_error(Replies& replies, const OperationContext& context, std::string_view text) {
    if (context.search_attempt) {
        return {.kind = ReplyKind::kError, .delivered = true};
    }
    return error(replies, text);
}

std::uint32_t default_iso_identifier(bool extended, const State& state) {
    if (!extended) {
        return kDefaultStandardHeader;
    }
    auto identifier = kDefaultExtendedHeader & kHeaderDataMask;
    if (state.tester_address_set && state.addressing.format == AddressFormat::kNormal) {
        constexpr std::uint32_t kKeepHighBytes = 0xFFFF00;
        identifier = (identifier & kKeepHighBytes) | state.tester_address;
    }
    return identifier;
}

TransmitHeader effective_transmit_header(const State& state) {
    TransmitHeader header = state.transmit;
    if (state.protocol && state.protocol->preset.j1939_protocol) {
        header.low24 = j1939::request_header_low24(
            header.low24,
            state.tester_address_set ? std::optional{state.tester_address} : std::nullopt);
        return header;
    }
    if (!header.low24 && state.protocol &&
        state.protocol->preset.transport == CanTransport::kIsoTp) {
        header.low24 = default_iso_identifier(state.protocol->preset.extended, state);
    }
    if (header.low24 && state.can_auto_format && state.protocol &&
        state.protocol->preset.extended &&
        state.protocol->preset.transport == CanTransport::kIsoTp &&
        state.addressing.format == AddressFormat::kMixed) {
        header.low24 = mixed_transmit_identifier(*header.low24);
    }
    return header;
}

bool prepare_remote_filters(const State& state, const can::Frame& frame,
                            j1939::PgnFilterBank& filters, J1939RequestContext& context) {
    if (!state.response_wait || !j1939_protocol_selected(state)) {
        return true;
    }

    if (filters.copy_filters_from(state.pgn_filters) != j1939::PgnFilterCopyResult::kCopied) {
        return false;
    }
    context.filters = filters.empty() ? nullptr : &filters;
    context.local_address = static_cast<std::uint8_t>(frame.id);
    context.timing = state.j1939_receive_timing;
    return true;
}

J1939Prepare add_automatic_pgn(const RequestView& request, const State& state,
                               j1939::PgnFilterBank& request_filters) {
    const auto kChunk = request_chunk(request, 0);
    if (!kChunk) {
        return J1939Prepare::kInvalid;
    }
    const auto kPgn =
        j1939::request_pgn(std::span{kChunk->data}.first(kChunk->dlc), state.j1939_at_data_order);
    if (!kPgn) {
        return J1939Prepare::kInvalid;
    }
    if (!request_filters.add({.pgn = *kPgn, .target = std::nullopt})) {
        return J1939Prepare::kOutOfMemory;
    }
    return J1939Prepare::kReady;
}
J1939Prepare prepare_j1939_request(const RequestView& request, const State& state,
                                   j1939::PgnFilterBank& request_filters,
                                   J1939RequestContext& context) {
    if (!state.response_wait) {
        return J1939Prepare::kReady;
    }
    context.local_address = static_cast<std::uint8_t>(request.id);
    context.timing = state.j1939_receive_timing;

    if (state.automatic_filtering && state.pgn_filters.empty() &&
        request_size(request) == j1939::kReversedRequestLength) {
        const auto kPrepared = add_automatic_pgn(request, state, request_filters);
        if (kPrepared != J1939Prepare::kReady) {
            return kPrepared;
        }
    } else if (request_filters.copy_filters_from(state.pgn_filters) !=
               j1939::PgnFilterCopyResult::kCopied) {
        return J1939Prepare::kOutOfMemory;
    }

    context.filters = request_filters.empty() ? nullptr : &request_filters;
    return J1939Prepare::kReady;
}

bool request_can_guards(const State& state, const OperationContext& context,
                        const RequestView& request) {
    return state.protocol && state.protocol->timing_configured && context.bus != nullptr &&
           context.clock != nullptr && effective_transmit_timeout_ms(state).has_value() &&
           response_policy_supported(state, request.response_count);
}

bool request_arguments_supported(const RequestView& request, const State& state,
                                 const OperationContext& context) {
    return request_supported(request, state, context.waiter != nullptr) &&

           (!state.response_wait || !j1939_protocol_selected(state) ||
            request.response_count != 0) &&
           (!waits_for_responses(state, request.response_count) ||
            effective_response_timeout_us(state) != 0 || context.control != nullptr);
}

bool response_policy_supported(const State& state, std::optional<std::uint8_t> response_count) {
    if (!waits_for_responses(state, response_count)) {
        return true;
    }

    if (j1939_protocol_selected(state)) {
        return true;
    }
    if (!explicit_receive_policy_ready(state) || !state.protocol) {
        return false;
    }
    return state.protocol->preset.transport == CanTransport::kRaw ||
           (state.flow_filters_ready && flow_reply_supported(state.flow_control));
}
}
