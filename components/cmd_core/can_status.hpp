#ifndef OBD2_CMD_CORE_CAN_STATUS_HPP
#define OBD2_CMD_CORE_CAN_STATUS_HPP
#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
namespace obd2::cmd {
[[nodiscard]] Execution read_can_status(can::Bus* bus, Replies& replies);
}
#endif
