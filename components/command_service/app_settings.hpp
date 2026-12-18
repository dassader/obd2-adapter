#ifndef OBD2_COMMAND_SERVICE_APP_SETTINGS_HPP
#define OBD2_COMMAND_SERVICE_APP_SETTINGS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"

#include <string_view>

namespace obd2 {
[[nodiscard]] cmd::Execution app_settings(std::string_view token, cmd::Replies& replies);
}
#endif
