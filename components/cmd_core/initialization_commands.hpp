#ifndef OBD2_CMD_CORE_INITIALIZATION_COMMANDS_HPP
#define OBD2_CMD_CORE_INITIALIZATION_COMMANDS_HPP

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {

[[nodiscard]] bool protocol_active(const State& state) noexcept;
[[nodiscard]] bool mark_initialized(State& state) noexcept;
[[nodiscard]] bool bypass_initialization(State& state) noexcept;
void clear_initialization(State& state) noexcept;

[[nodiscard]] std::optional<Execution> apply_initialization_command(std::string_view command,
                                                                    State& state, Replies& replies);

}

#endif
