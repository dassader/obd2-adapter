#include "cmd_core/interpreter.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/command.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/mixed_policy.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "monitor_commands.hpp"
#include "transport_routes.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {

[[nodiscard]] bool dispatch_blocked(std::string_view token, bool batching, bool in_batch) {
    const bool kBlockedString =
        batching &&
        (token.starts_with("AT@3") || token.starts_with("STSATI") || token.starts_with("STBTDN") ||
         token.starts_with("STS@1") || token.starts_with("STSDI"));
    return (in_batch && token.starts_with("STBC")) || kBlockedString;
}
bool command_busy(std::string_view token, const State& state, const CommandExtensions* extensions,
                  can::Bus* bus) {
    if (token.starts_with("LT") || token.starts_with("AT+LINBUS") ||
        token.starts_with("AT+CANBUS")) {
        return false;
    }
    if (extensions != nullptr && !extensions->permits_command(token, state)) {
        return true;
    }
    return bus != nullptr && mixed_configuration_conflicts(token, state, *bus);
}
}

bool Interpreter::execute(std::string_view command, Output& output, OperationControl* control) {

    if (command.find_first_not_of(' ') == std::string_view::npos) {
        if (previous_input_.view().empty()) {
            return error(output);
        }
        command = previous_input_.view();
    } else {
        if (!previous_input_.assign(command)) {
            return error(output, "OUT OF MEMORY");
        }
    }
    return execute_line(command, output, control);
}

bool Interpreter::execute_line(std::string_view command, Output& output,
                               OperationControl* control) {
    const bool kBatched = state_.batching && command.find('|') != std::string_view::npos;
    Replies replies{
        output,
        state_,
        {.enabled = kBatched, .format = state_.batch_format, .previous_ok = previous_batch_ok_}};
    if (!kBatched) {
        previous_batch_ok_ = false;
        const auto kResult = dispatch(command, replies, false, control);
        synchronize_routes(state_, bus_);
        if (!kResult.delivered) {
            return false;
        }
        return kResult.prompt_written ? true : replies.finish();
    }
    return execute_batch(command, replies, control);
}
bool Interpreter::execute_batch(std::string_view command, Replies& replies,
                                OperationControl* control) {
    for (;;) {
        const auto kDelimiter = command.find('|');
        const auto kResult = dispatch(command.substr(0, kDelimiter), replies, true, control);
        synchronize_routes(state_, bus_);

        previous_batch_ok_ = kResult.delivered && replies.previous_ok();
        if (!kResult.delivered) {
            return false;
        }
        if (kResult.prompt_written) {
            return true;
        }
        if (kResult.kind == ReplyKind::kError || kDelimiter == std::string_view::npos) {
            return replies.finish();
        }
        command.remove_prefix(kDelimiter + 1);
    }
}

std::optional<Execution> Interpreter::dispatch_management(const Command& command, Replies& replies,
                                                          bool in_batch) {
    if (!command.canonical().starts_with("AT+") && !command.canonical().starts_with("LT")) {
        return std::nullopt;
    }
    previous_input_.clear();
    if (state_.batching || in_batch) {
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "?")};
    }
    if (command.canonical().starts_with("AT+CANBUS")) {
        return select_bus(command.canonical(), replies);
    }
    return management_ == nullptr ? std::nullopt : management_(command, replies);
}

void Interpreter::record_storage_result(const Execution& result, std::string_view token) {
    if (result.reset_applied) {
        filter_reopen_pending_ = false;
        previous_input_.clear();
        request_timing_.consume();
        invalidate_transport_history();
    }
    if (result.kind == ReplyKind::kOk && token == "ATD") {
        filter_reopen_pending_ = false;
        invalidate_transport_history();
    }
}
Execution Interpreter::dispatch(std::string_view command, Replies& replies, bool in_batch,
                                OperationControl* control) {
    const Command kCommand{command, state_.text_allocate};
    if (!kCommand.valid()) {
        return {.kind = ReplyKind::kError,
                .delivered = replies.write(ReplyKind::kError, "OUT OF MEMORY")};
    }
    const auto kToken = kCommand.canonical();
    if (command_busy(kToken, state_, extensions_, bus_)) {
        return {.kind = ReplyKind::kError,
                .delivered = replies.write(ReplyKind::kError, "BUS BUSY")};
    }
    if (dispatch_blocked(kToken, state_.batching, in_batch)) {
        return {.kind = ReplyKind::kError, .delivered = replies.write(ReplyKind::kError, "?")};
    }
    if (const auto kManagement = dispatch_management(kCommand, replies, in_batch)) {
        return *kManagement;
    }
    if (const auto kStorage = dispatch_storage(kCommand, kToken, replies, control)) {
        record_storage_result(*kStorage, kToken);
        return *kStorage;
    }
    if (const auto kTransport = dispatch_transport(kToken, replies)) {
        if (kTransport->kind == ReplyKind::kOk && kToken != "ATFE" && kToken != "ATSS") {
            invalidate_transport_history();
        }
        return *kTransport;
    }
    return dispatch_request_operation(kToken, replies, control);
}
Execution Interpreter::dispatch_request_operation(std::string_view token, Replies& replies,
                                                  OperationControl* control) {
    if (const auto kMonitor = apply_monitor(token, state_,
                                            {.bus = bus_,
                                             .clock = clock_,
                                             .waiter = waiter_,
                                             .control = control,
                                             .timing = &request_timing_,
                                             .periodic = periodic_},
                                            replies)) {
        return *kMonitor;
    }
    return apply_request_lifecycle(token, replies, control);
}

bool Interpreter::error(Output& output, std::string_view text) const {
    Replies replies{output, state_};
    return replies.write(ReplyKind::kError, text) && replies.finish();
}
}
