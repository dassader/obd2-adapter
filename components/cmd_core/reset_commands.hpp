#ifndef OBD2_CMD_CORE_RESET_COMMANDS_HPP
#define OBD2_CMD_CORE_RESET_COMMANDS_HPP

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/runtime_defaults.hpp"
#include "cmd_core/state.hpp"
#include "config_core/identity_store.hpp"
#include "config_core/protocol_store.hpp"

#include <functional>
#include <optional>
#include <string_view>

namespace obd2::cmd {

struct AdapterResetContext {
    std::reference_wrapper<const RuntimeDefaults> defaults;
    can::Bus* bus{nullptr};
    can::Clock* clock{nullptr};
    can::DeadlineWaiter* waiter{nullptr};
    OperationControl* control{nullptr};
    config::ProtocolStore* protocol_store{nullptr};
    config::IdentityStore* identity_store{nullptr};

    void (*reset_periodic_messages)(void* owner){nullptr};
    void* periodic_owner{nullptr};
};

[[nodiscard]] std::optional<Execution> apply_reset_command(std::string_view command, State& state,
                                                           AdapterResetContext context,
                                                           Replies& replies);

}

#endif
