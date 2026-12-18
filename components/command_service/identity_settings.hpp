#ifndef OBD2_COMMAND_SERVICE_IDENTITY_SETTINGS_HPP
#define OBD2_COMMAND_SERVICE_IDENTITY_SETTINGS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"

#include <string_view>

namespace obd2 {
[[nodiscard]] cmd::Execution
identity_settings(std::string_view token, config::IdentityStore& storage, cmd::Replies& replies);
}
#endif
