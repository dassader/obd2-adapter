#include "address_commands.hpp"
#include "can_core/bus.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/mixed_policy.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "filter_commands.hpp"
#include "hardware_filter_commands.hpp"
#include "header_commands.hpp"
#include "initialization_commands.hpp"
#include "protocol_commands.hpp"
#include "protocol_memory.hpp"
#include "request_commands.hpp"
#include "request_sender.hpp"
#include "tester_address_commands.hpp"
#include "transport_routes.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
void Interpreter::invalidate_transport_history() {
    request_timing_.adaptive().reset();
    if (periodic_ != nullptr) {
        periodic_->cancel_transfer();
    }
}

bool Interpreter::load_saved_protocol() {
    return protocol_storage_ != nullptr && bus_ != nullptr &&
           restore_saved_protocol(state_, protocol_storage_, bus_->clock_hz());
}

std::optional<Execution> Interpreter::reopen_hardware_filter(Replies& replies) {
    if (!state_.protocol || bus_ == nullptr) {
        filter_reopen_pending_ = true;
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "CAN ERROR")};
    }
    const auto kOptions = with_hardware_acceptance(
        state_.hardware_filter, state_.protocol->preset.receive_id_width, state_.protocol->options);
    if (bus_->open(kOptions) != can::BusResult::kOk) {
        filter_reopen_pending_ = true;
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "CAN ERROR")};
    }
    return std::nullopt;
}
bool Interpreter::update_hardware_filter(std::string_view token) {
    bool applied = true;
    if (token == "STFAC") {
        clear_all_filters(state_);
    } else {
        applied = apply_hardware_filter_change(token, state_) == HardwareFilterChange::kOk;
    }
    return applied;
}
std::optional<Execution> Interpreter::apply_hardware_filter_lifecycle(std::string_view token,
                                                                      Replies& replies) {
    if (!changes_hardware_filter(token)) {
        return std::nullopt;
    }
    const bool kNeedsReopen = bus_ != nullptr && (filter_reopen_pending_ || bus_->is_open());
    if (kNeedsReopen && bus_->close() != can::BusResult::kOk) {

        filter_reopen_pending_ = true;
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "CAN ERROR")};
    }
    if (!update_hardware_filter(token)) {
        filter_reopen_pending_ = kNeedsReopen;
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "?")};
    }

    invalidate_transport_history();
    if (kNeedsReopen) {
        if (const auto kFailed = reopen_hardware_filter(replies)) {
            return kFailed;
        }
    }
    filter_reopen_pending_ = false;
    return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}

std::optional<Execution> Interpreter::apply_protocol_lifecycle(std::string_view token,
                                                               Replies& replies) {
    constexpr std::string_view kNativePrefix = "STP";
    if (token.starts_with(kNativePrefix)) {
        if (const auto kNumber = decimal_number(token.substr(kNativePrefix.size()))) {
            return select_native(*kNumber, replies);
        }
    }
    const auto kProtocol = ProtocolCommands{state_, bus_, protocol_storage_, replies}.apply(token);
    if (!kProtocol) {
        return std::nullopt;
    }
    if (kProtocol->kind == ReplyKind::kOk && (token == "ATPC" || token == "STPO")) {
        filter_reopen_pending_ = false;
    }
    return kProtocol;
}

Execution Interpreter::apply_request_lifecycle(std::string_view token, Replies& replies,
                                               OperationControl* control) {
    bool valid_response_observed = false;
    bool request_candidate = false;
    if (filter_reopen_pending_ && state_.protocol && effective_transmit_timeout_ms(state_)) {
        const auto kView = request_view(token, state_.transmit, state_.protocol->preset.extended);
        request_candidate = token.starts_with("STPX") ||
                            (kView && request_supported(*kView, state_, waiter_ != nullptr));
    }
    const bool kWasOpenBeforeRequest = request_candidate && bus_ != nullptr && bus_->is_open();
    const auto kRequest = dispatch_request(token, state_,
                                           {.bus = bus_,
                                            .clock = clock_,
                                            .waiter = waiter_,
                                            .control = control,
                                            .valid_response_observed = &valid_response_observed,
                                            .timing = &request_timing_,
                                            .periodic = periodic_},
                                           replies);
    if (request_candidate && !kWasOpenBeforeRequest && bus_ != nullptr && bus_->is_open()) {

        filter_reopen_pending_ = false;
    }
    note_validated_response(valid_response_observed);
    return kRequest;
}

std::optional<Execution> Interpreter::apply_filter_chain(std::string_view token, Replies& replies) {
    if (const auto kAddress = apply_address_command(token, state_, replies)) {
        return kAddress;
    }
    if (const auto kTester = apply_tester_address(token, state_, replies)) {
        return kTester;
    }
    if (const auto kHardwareLifecycle = apply_hardware_filter_lifecycle(token, replies)) {
        return kHardwareLifecycle;
    }
    if (const auto kHardware = apply_hardware_filter(token, state_, replies)) {
        return kHardware;
    }
    if (const auto kFilter = apply_filter(token, state_, replies)) {
        return kFilter;
    }
    const auto kHeader = apply_header(token, state_.transmit, replies);
    if (!kHeader) {
        return std::nullopt;
    }
    if (kHeader->kind == ReplyKind::kOk && token.starts_with("ATSH")) {

        apply_tester_source_address(state_);
        refresh_default_iso_flow_filter(state_);
    }
    return kHeader;
}

void Interpreter::note_validated_response(bool observed) {
    if (!observed) {
        return;
    }
    if (state_.response_wait) {
        (void)mark_initialized(state_);
    }
    if (!state_.protocol_memory || !state_.protocol_to_remember) {
        return;
    }
    if (remember_detected_protocol(state_, protocol_storage_, *state_.protocol_to_remember)) {
        state_.protocol_to_remember.reset();
    }
}
}
