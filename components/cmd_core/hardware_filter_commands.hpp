#ifndef OBD2_CMD_CORE_HARDWARE_FILTER_COMMANDS_HPP
#define OBD2_CMD_CORE_HARDWARE_FILTER_COMMANDS_HPP

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
enum class HardwareFilterChange : std::uint8_t { kNotHandled, kInvalid, kOk };

[[nodiscard]] HardwareFilterChange apply_hardware_filter_change(std::string_view command,
                                                                State& state);

[[nodiscard]] std::optional<Execution> apply_hardware_filter(std::string_view command, State& state,
                                                             Replies& replies);

[[nodiscard]] bool changes_hardware_filter(std::string_view command);
}

#endif
