#include "cmd_core/command.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/mixed_policy.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/runtime_defaults.hpp"
#include "cmd_core/state.hpp"
#include "compatibility_commands.hpp"
#include "flow_settings.hpp"
#include "identity_queries.hpp"
#include "initialization_commands.hpp"
#include "periodic_commands.hpp"
#include "persistent_commands.hpp"
#include "protocol_memory_commands.hpp"
#include "protocol_status.hpp"
#include "reset_commands.hpp"
#include "settings.hpp"
#include "transport_routes.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
const PeriodicPolicy* Interpreter::periodic_policy() const {
    return periodic_ != nullptr ? periodic_->configured_policy() : nullptr;
}

void Interpreter::reset_periodic_messages() {

    state_.periodic.reset();
}

std::optional<Execution> Interpreter::dispatch_storage(const Command& command,
                                                       std::string_view token, Replies& replies,
                                                       OperationControl* control) {
    if (const auto kPeriodic = apply_periodic(
            token, state_, {.bus = bus_, .clock = clock_, .policy = periodic_policy()}, replies)) {
        return kPeriodic;
    }
    if (const auto kSetting = apply_setting(token, state_, replies)) {
        if (kSetting->kind == ReplyKind::kOk && token != "ATAL" && token != "ATNL") {
            invalidate_transport_history();
        }
        return kSetting;
    }
    if (const auto kPersistent = apply_persistent_command(command,
                                                          {.identifier = storage_,
                                                           .user_byte = user_byte_storage_,
                                                           .identity = identity_storage_},
                                                          replies)) {
        return kPersistent;
    }
    if (const auto kIdentity = apply_identity_query(token, identity_storage_, replies)) {
        return kIdentity;
    }
    return dispatch_factory_commands(token, replies, control);
}
std::optional<Execution> Interpreter::dispatch_factory_commands(std::string_view token,
                                                                Replies& replies,
                                                                OperationControl* control) {
    if (const auto kDefaults = apply_runtime_default_command(
            token, state_,
            {.defaults = runtime_defaults_, .bus = bus_, .protocol_store = protocol_storage_},
            replies)) {
        return kDefaults;
    }
    if (const auto kInitialization = apply_initialization_command(token, state_, replies)) {
        return kInitialization;
    }
    if (const auto kReset =
            apply_reset_command(token, state_,
                                {.defaults = runtime_defaults_,
                                 .bus = bus_,
                                 .clock = clock_,
                                 .waiter = waiter_,
                                 .control = control,
                                 .protocol_store = protocol_storage_,
                                 .identity_store = identity_storage_,
                                 .reset_periodic_messages = &Interpreter::periodic_reset_callback,
                                 .periodic_owner = this},
                                replies)) {
        return kReset;
    }
    return apply_protocol_memory_command(token, state_, replies);
}

std::optional<Execution> Interpreter::dispatch_transport(std::string_view token, Replies& replies) {
    if (const auto kCompatibility = apply_compatibility(token, replies)) {
        return kCompatibility;
    }
    if (const auto kFlow =
            apply_flow_setting(token, state_.flow_control, state_.flow_pairs, replies)) {
        return kFlow;
    }
    if (const auto kFilter = apply_filter_chain(token, replies)) {
        return kFilter;
    }
    if (const auto kProtocolStatus = apply_protocol_status(token, state_, replies)) {
        return kProtocolStatus;
    }
    return apply_protocol_lifecycle(token, replies);
}
}
