#ifndef OBD2_CMD_CORE_PAIR_COMMANDS_HPP
#define OBD2_CMD_CORE_PAIR_COMMANDS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/replies.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution> apply_pair_command(std::string_view command,
                                                          FlowPairList& pairs, Replies& replies);
}
#endif
