#ifndef OBD2_LIN_COMMANDS_COMMANDS_HPP
#define OBD2_LIN_COMMANDS_COMMANDS_HPP
#include "cmd_core/execution.hpp"
#include "lin_runtime/runtime.hpp"
namespace obd2::lin {
[[nodiscard]] cmd::Execution command(Runtime& port, Connection connection, std::string_view token,
                                     cmd::Replies& replies);
}
#endif
