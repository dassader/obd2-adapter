#ifndef OBD2_CMD_CORE_IDENTIFIER_COMMANDS_HPP
#define OBD2_CMD_CORE_IDENTIFIER_COMMANDS_HPP
#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/store.hpp"

#include <optional>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution> apply_identifier(const Command& command,
                                                        config::Store* storage, Replies& replies);
}
#endif
