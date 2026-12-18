#include "request_commands.hpp"

#include "can_core/bus.hpp"
#include "can_responses.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_internal.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd::request {}
namespace obd2::cmd {
Execution apply_request(std::string_view canonical, const State& state, OperationContext context,
                        Replies& replies) {
    using namespace request;

    if (state.unsupported_protocol) {
        if (!valid_request_text(canonical)) {
            return request_error(replies, context, "?");
        }
        return {.kind = ReplyKind::kNoData,
                .delivered = replies.write(ReplyKind::kNoData, "NO DATA")};
    }
    if (!state.protocol) {
        return request_error(replies, context, "?");
    }
    const auto& k_protocol = *state.protocol;
    const auto kRequest =
        request_view(canonical, effective_transmit_header(state), k_protocol.preset.extended);
    return kRequest ? apply_request_view(*kRequest, state, context, replies)
                    : request_error(replies, context, "?");
}
Execution apply_request_view(const RequestView& request, const State& state,
                             OperationContext context, Replies& replies) {
    using namespace request;
    if (!request_can_guards(state, context, request) ||
        !request_arguments_supported(request, state, context)) {
        return request_error(replies, context, "?");
    }
    J1939RequestContext j1939_context;
    j1939::PgnFilterBank request_filters{state.receive_allocate};
    if (j1939_protocol_selected(state)) {
        switch (prepare_j1939_request(request, state, request_filters, j1939_context)) {
        case J1939Prepare::kOutOfMemory:
            return request_error(replies, context, "OUT OF MEMORY");
        case J1939Prepare::kInvalid:
            return request_error(replies, context, "?");
        case J1939Prepare::kReady:
        default:
            break;
        }
    }
    return CanTransaction{state, context, replies, j1939_context}.run(request);
}

Execution dispatch_request(std::string_view canonical, State& state, OperationContext context,
                           Replies& replies) {
    using namespace request;

    if (canonical == "ATRTR") {
        return apply_rtr(state, context, replies);
    }

    if (!canonical.starts_with("STPX") && !valid_request_text(canonical)) {
        return request_error(replies, context, "?");
    }
    if (context.bus != nullptr && context.clock != nullptr && !context.bus->is_open() &&
        !refresh_user_selection(state, context.bus->clock_hz())) {
        return request_error(replies, context, "?");
    }

    if (canonical.starts_with("STPX")) {
        return apply_stpx(canonical, state, context, replies);
    }
    if (const auto kSearch = apply_automatic_request(canonical, state, context, replies)) {
        return *kSearch;
    }
    return apply_request(canonical, state, context, replies);
}

Execution apply_rtr(const State& state, OperationContext context, Replies& replies) {
    using namespace request;

    if (!state.protocol || !state.protocol->timing_configured || state.unsupported_protocol ||
        context.bus == nullptr || context.clock == nullptr || !context.bus->is_open() ||
        state.protocol->options.listen_only || !response_policy_supported(state) ||
        !effective_transmit_timeout_ms(state) ||
        (state.response_wait && effective_response_timeout_us(state) == 0 &&
         context.control == nullptr)) {
        return request_error(replies, context, "?");
    }
    const auto kId =
        transmit_identifier(effective_transmit_header(state), state.protocol->preset.extended);
    if (!kId) {
        return request_error(replies, context, "?");
    }
    const can::Frame kRemote{.id = *kId,
                             .dlc = static_cast<std::uint8_t>(
                                 state.protocol->preset.variable_dlc ? 0 : can::kMaximumDataLength),
                             .extended = state.protocol->preset.extended,
                             .remote = true};
    j1939::PgnFilterBank filters{state.receive_allocate};
    J1939RequestContext remote_context;
    if (!prepare_remote_filters(state, kRemote, filters, remote_context)) {
        return request_error(replies, context, "OUT OF MEMORY");
    }
    return CanTransaction{state, context, replies, remote_context}.run_remote(kRemote);
}
}
