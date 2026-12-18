#ifndef OBD2_WIFI_SCAN_COMMAND_HPP
#define OBD2_WIFI_SCAN_COMMAND_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"

#include <string>
#include <string_view>
namespace obd2 {
[[nodiscard]] std::string escaped_ssid(std::string_view text);
[[nodiscard]] cmd::Execution wifi_scan_command(cmd::Replies& replies);
}
#endif
