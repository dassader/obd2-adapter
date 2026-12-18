#ifndef OBD2_BUS_COMMANDS_HPP
#define OBD2_BUS_COMMANDS_HPP
#include "bus_manager/manager.hpp"
#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"

#include <optional>
namespace obd2 {
[[nodiscard]] std::optional<cmd::Execution> bus_command(bus::Manager& manager,
                                                        lin::Connection connection,
                                                        const cmd::Command& command,
                                                        cmd::Replies& replies);
}
#endif
