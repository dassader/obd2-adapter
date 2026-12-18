#ifndef OBD2_CMD_CORE_PERIODIC_COMMANDS_HPP
#define OBD2_CMD_CORE_PERIODIC_COMMANDS_HPP

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {

struct PeriodicCommandContext {
    can::Bus* bus{nullptr};
    can::Clock* clock{nullptr};
    const PeriodicPolicy* policy{nullptr};
};

[[nodiscard]] std::optional<Execution> apply_periodic(std::string_view command, State& state,
                                                      PeriodicCommandContext context,
                                                      Replies& replies);
}

#endif
