#include "persistent_commands.hpp"

#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "identifier_commands.hpp"
#include "identity_commands.hpp"
#include "user_byte_commands.hpp"

#include <optional>
namespace obd2::cmd {
std::optional<Execution> apply_persistent_command(const Command& command, PersistentStores stores,
                                                  Replies& replies) {
    if (const auto kIdentifier = apply_identifier(command, stores.identifier, replies)) {
        return kIdentifier;
    }
    if (const auto kIdentity = apply_identity(command, stores.identity, replies)) {
        return kIdentity;
    }
    return apply_user_byte(command.canonical(), stores.user_byte, replies);
}
}
