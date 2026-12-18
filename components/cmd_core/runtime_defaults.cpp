#include "cmd_core/runtime_defaults.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "initialization_commands.hpp"
#include "protocol_memory.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
Execution error(Replies& replies, std::string_view text) {
    return {.kind = ReplyKind::kError, .delivered = replies.write(ReplyKind::kError, text)};
}

Execution ok(Replies& replies) {
    return {.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
void restore_protocol_defaults(State& state, const RuntimeDefaults& defaults) {
    state.protocol = defaults.protocol;
    state.user1_options = defaults.user1_options;
    state.user1_divisor = defaults.user1_divisor;
    state.user2_options = defaults.user2_options;
    state.user2_divisor = defaults.user2_divisor;
    state.user_profile_dirty = false;
    state.pending_user_bitrate_override = false;
    state.protocol_selection = defaults.protocol_selection;
    state.automatic_start = defaults.automatic_start;
    state.unsupported_protocol = defaults.unsupported_protocol;
    state.protocol_memory = defaults.protocol_memory;
    state.protocol_to_remember.reset();
}
void restore_filter_defaults(State& state, const RuntimeDefaults& defaults) {
    state.block_filters.clear();
    state.pass_filters.clear();
    state.flow_filters.clear();
    state.automatic_flow_filter = defaults.automatic_flow_filter;
    state.hardware_filter = defaults.hardware_filter;
    state.tester_address = defaults.tester_address;
    state.tester_address_set = defaults.tester_address_set;
    state.receive_address_override = defaults.receive_address_override;
    state.transmitter_filter = defaults.transmitter_filter;
    state.pass_filters_ready = false;
    state.flow_filters_ready = defaults.automatic_flow_filter.has_value();
    state.automatic_filtering = defaults.automatic_filtering;
    state.automatic_filtering_requested = defaults.automatic_filtering;
}
void restore_transport_defaults(State& state, const RuntimeDefaults& defaults) {
    state.transmit_timeout_ms = defaults.transmit_timeout_ms;
    state.response_timeout_us = defaults.response_timeout_us;
    state.response_timer_source = defaults.response_timer_source;
    state.can_timeout_multiplier = defaults.can_timeout_multiplier;
    state.j1939_timeout_multiplier = defaults.j1939_timeout_multiplier;
    state.j1939_at_data_order = defaults.j1939_at_data_order;
    state.j1939_header_formatting = defaults.j1939_header_formatting;

    state.j1939_receive_timing.reset();
    state.pgn_filters.clear();
    state.pgn_flow_classification = true;
    state.adaptive_timing = defaults.adaptive_timing;
    state.response_wait = defaults.response_wait;
    state.confirm_transmit = defaults.confirm_transmit;
    state.can_auto_format = defaults.can_auto_format;
    state.receive_segmentation = defaults.receive_segmentation;
    state.flow_control_timeout_us = defaults.flow_control_timeout_us;
    state.consecutive_timeout_us = defaults.consecutive_timeout_us;
    state.request_interval_us = defaults.request_interval_us;
    state.transmit_segmentation = defaults.transmit_segmentation;
    state.separation_time_us = defaults.separation_time_us;
    state.silent_monitoring = defaults.silent_monitoring;
}

}

RuntimeDefaults default_runtime_defaults() {
    return {};
}

void restore_runtime_defaults(State& state, const RuntimeDefaults& defaults) {
    restore_protocol_defaults(state, defaults);
    state.transmit = defaults.transmit;
    state.addressing = defaults.addressing;
    state.flow_control = defaults.flow_control;
    state.flow_pairs.clear();
    state.presentation = defaults.presentation;
    restore_filter_defaults(state, defaults);
    restore_transport_defaults(state, defaults);
    state.echo = defaults.echo;
    state.linefeeds = defaults.linefeeds;
    state.batching = defaults.batching;
    state.batch_format = defaults.batch_format;
    clear_initialization(state);
}

std::optional<Execution> apply_runtime_default_command(std::string_view command, State& state,
                                                       RuntimeResetContext context,
                                                       Replies& replies) {
    if (command != "ATD") {
        return std::nullopt;
    }
    if (context.bus != nullptr && context.bus->close() != can::BusResult::kOk) {

        return error(replies, "CAN ERROR");
    }
    restore_runtime_defaults(state, context.defaults.get());
    if (context.bus != nullptr) {
        (void)restore_saved_protocol(state, context.protocol_store, context.bus->clock_hz());
    }
    return ok(replies);
}
}
