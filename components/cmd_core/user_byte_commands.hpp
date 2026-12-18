#ifndef OBD2_CMD_CORE_USER_BYTE_COMMANDS_HPP
#define OBD2_CMD_CORE_USER_BYTE_COMMANDS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/user_byte_store.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution>
apply_user_byte(std::string_view command, config::UserByteStore* storage, Replies& replies);
}
#endif
