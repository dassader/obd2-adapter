#ifndef OBD2_CMD_CORE_HEADER_COMMANDS_HPP
#define OBD2_CMD_CORE_HEADER_COMMANDS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/transmit.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution> apply_header(std::string_view command,
                                                    TransmitHeader& header, Replies& replies);
}
#endif
