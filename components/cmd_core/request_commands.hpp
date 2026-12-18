#ifndef OBD2_CMD_CORE_REQUEST_COMMANDS_HPP
#define OBD2_CMD_CORE_REQUEST_COMMANDS_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
[[nodiscard]] Execution apply_request(std::string_view canonical, const State& state,
                                      OperationContext context, Replies& replies);

[[nodiscard]] Execution apply_request_view(const RequestView& request, const State& state,
                                           OperationContext context, Replies& replies);
[[nodiscard]] Execution apply_stpx(std::string_view token, State& state, OperationContext context,
                                   Replies& replies);

[[nodiscard]] Execution dispatch_request(std::string_view canonical, State& state,
                                         OperationContext context, Replies& replies);
[[nodiscard]] Execution apply_rtr(const State& state, OperationContext context, Replies& replies);
[[nodiscard]] std::optional<Execution> apply_automatic_request(std::string_view canonical,
                                                               State& state,
                                                               OperationContext context,
                                                               Replies& replies);
}
#endif
