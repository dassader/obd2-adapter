#ifndef OBD2_CMD_CORE_FILTER_COMMANDS_HPP
#define OBD2_CMD_CORE_FILTER_COMMANDS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {

void clear_all_filters(State& state);
[[nodiscard]] std::optional<Execution> apply_filter(std::string_view command, State& state,
                                                    Replies& replies);
}
#endif
