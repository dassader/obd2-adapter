#include "can_core/bus.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/runtime_defaults.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
Execution reply(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
}
Execution Interpreter::select_bus(std::string_view token, Replies& replies) {
    if (bus_ == nullptr || bus_->physical_count() == 0) {
        return reply(replies, ReplyKind::kError, "?");
    }
    if (token == "AT+CANBUS?") {
        return {.kind = ReplyKind::kData, .delivered = replies.decimal(selected_bus_)};
    }
    constexpr std::string_view kPrefix = "AT+CANBUS=";
    const auto kRequested =
        token.starts_with(kPrefix) ? decimal_number(token.substr(kPrefix.size())).value_or(0) : 0;
    if (kRequested == 0 || token[kPrefix.size()] == '0') {
        return reply(replies, ReplyKind::kError, "?");
    }
    if (kRequested != selected_bus_) {
        if (const auto kFailure =
                switch_bus(kRequested, can::PhysicalSelection::kIdleOnly, replies)) {
            return *kFailure;
        }
    }
    return reply(replies, ReplyKind::kOk, "OK");
}
std::optional<Execution> Interpreter::prepare_native_bus(const ProtocolPreset& preset,
                                                         Replies& replies) {
    if (preset.id == NativePreset::kMsCanRaw11) {
        return switch_bus(can::kCan2Bus, can::PhysicalSelection::kReplaceProtocol, replies);
    }
    if (bus_->close() != can::BusResult::kOk) {
        return reply(replies, ReplyKind::kError, "CAN ERROR");
    }
    return std::nullopt;
}
std::optional<Execution> Interpreter::switch_bus(unsigned index, can::PhysicalSelection selection,
                                                 Replies& replies) {
    if (bus_ == nullptr || index > bus_->physical_count()) {
        return reply(replies, ReplyKind::kError, "?");
    }
    if ((extensions_ != nullptr && extensions_->binding_busy()) || !state_.periodic.empty()) {
        return reply(replies, ReplyKind::kError, "BUS BUSY");
    }
    const auto kResult = bus_->select_physical(index, selection);
    if (kResult == can::BusResult::kFailure) {
        return reply(replies, ReplyKind::kError, "CAN ERROR");
    }
    if (kResult != can::BusResult::kOk) {
        return reply(replies, ReplyKind::kError,
                     kResult == can::BusResult::kBusy ? "BUS BUSY" : "?");
    }
    if (selected_bus_ != index) {
        selected_bus_ = index;
        reset_bus_settings();
    }
    return std::nullopt;
}
void Interpreter::reset_bus_settings() {
    if (extensions_ != nullptr) {
        extensions_->binding_changed();
    }

    auto defaults = runtime_defaults_;
    defaults.echo = state_.echo;
    defaults.linefeeds = state_.linefeeds;
    defaults.presentation = state_.presentation;
    restore_runtime_defaults(state_, defaults);
    filter_reopen_pending_ = false;
    request_timing_.consume();
    invalidate_transport_history();
}
}
