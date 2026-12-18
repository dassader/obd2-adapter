#ifndef OBD2_CMD_CORE_PROTOCOL_STATUS_HPP
#define OBD2_CMD_CORE_PROTOCOL_STATUS_HPP

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {

[[nodiscard]] std::optional<Execution> apply_protocol_status(std::string_view command,
                                                             const State& state, Replies& replies);

}

#endif
