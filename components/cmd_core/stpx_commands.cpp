#include "cmd_core/execution.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/stpx.hpp"
#include "cmd_core/transmit.hpp"
#include "initialization_commands.hpp"
#include "request_commands.hpp"
#include "request_internal.hpp"
#include "stpx_overrides.hpp"

#include <string_view>

namespace obd2::cmd {
namespace {
Execution execute_stpx(const StpxParameters& parameters, State& state, OperationContext context,
                       Replies& replies) {
    const StpxOverrides kOverrides{state, parameters};
    if (!state.protocol) {
        return request::request_error(replies, context, "?");
    }
    const auto kId = transmit_identifier(request::effective_transmit_header(state),
                                         state.protocol->preset.extended);
    if (!kId) {
        return request::request_error(replies, context, "?");
    }
    const RequestView kRequest{.id = *kId,
                               .extended = state.protocol->preset.extended,
                               .hex_data = parameters.data,
                               .response_count = parameters.responses};
    return apply_request_view(kRequest, state, context, replies);
}
}
Execution apply_stpx(std::string_view token, State& state, OperationContext context,
                     Replies& replies) {
    const auto kParameters = parse_stpx(token);
    if (!kParameters || kParameters->length || !state.protocol || state.unsupported_protocol) {
        return request::request_error(replies, context, "?");
    }
    const auto kResult = execute_stpx(*kParameters, state, context, replies);
    if (context.valid_response_observed != nullptr && *context.valid_response_observed) {
        (void)mark_initialized(state);
    }
    return kResult;
}
}
