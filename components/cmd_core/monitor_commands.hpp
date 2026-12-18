#ifndef OBD2_CMD_CORE_MONITOR_COMMANDS_HPP
#define OBD2_CMD_CORE_MONITOR_COMMANDS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution> apply_monitor(std::string_view command, State& state,
                                                     OperationContext context, Replies& replies);
}
#endif
