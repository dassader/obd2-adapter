#ifndef OBD2_CMD_CORE_IDENTITY_COMMANDS_HPP
#define OBD2_CMD_CORE_IDENTITY_COMMANDS_HPP
#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"

#include <optional>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution>
apply_identity(const Command& command, config::IdentityStore* storage, Replies& replies);
}
#endif
