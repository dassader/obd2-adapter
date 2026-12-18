#ifndef OBD2_WIRELESS_COMMANDS_HPP
#define OBD2_WIRELESS_COMMANDS_HPP
#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"

#include <optional>
namespace obd2 {
[[nodiscard]] std::optional<cmd::Execution> wireless_command(const cmd::Command& command,
                                                             cmd::Replies& replies);
}
#endif
