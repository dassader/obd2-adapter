#ifndef OBD2_CMD_CORE_PERSISTENT_COMMANDS_HPP
#define OBD2_CMD_CORE_PERSISTENT_COMMANDS_HPP
#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"
#include "config_core/store.hpp"
#include "config_core/user_byte_store.hpp"

#include <optional>
namespace obd2::cmd {
struct PersistentStores {
    config::Store* identifier{nullptr};
    config::UserByteStore* user_byte{nullptr};
    config::IdentityStore* identity{nullptr};
};
[[nodiscard]] std::optional<Execution>
apply_persistent_command(const Command& command, PersistentStores stores, Replies& replies);
}
#endif
