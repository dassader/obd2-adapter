#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace obd2::tp20 {
namespace {}
Channel* Engine::find(std::uint8_t unit) {
    for (auto& channel : channels_) {
        if (channel.state != ChannelState::kAbsent && channel.unit == unit) {
            return &channel;
        }
    }
    return nullptr;
}
Channel* Engine::selected() {
    return selection_ ? find(*selection_) : nullptr;
}
bool Engine::owns_bus() const {
    return managed_ || bus_fault_;
}
void Engine::acknowledge_reply() {
    ready_ = false;
    output_size_ = 0;
}
void Engine::new_owner(bool binding_changed) {
    if (managed_ || pending_) {
        return;
    }
    if (binding_changed) {
        quarantine_.fill(0);
    }
    next_generation_ = 0;
    next_error_ = 0;
    error_count_ = 0;
    error_head_ = 0;
    error_lost_ = 0;
    selection_.reset();
    target_.reset();
    foreground_.reset();
    detached_ = false;
}
bool Engine::submit(std::string_view normalized) {
    if (ready_ || foreground_) {
        return false;
    }
    const auto kParsed = parse_command(normalized);
    if (kParsed.error != ParseError::kNone) {
        constexpr std::array<std::string_view, 7> kNames{"NONE",  "SYNTAX", "SYNTAX", "RANGE",
                                                         "RANGE", "LIMIT",  "NONE"};
        constexpr std::array<std::string_view, 7> kDetails{
            "NONE", "COMMAND", "ARGUMENT", "UNIT", "PARAMETER", "PAYLOAD", "NONE"};
        const auto kError = static_cast<std::size_t>(kParsed.error);
        error({.name = kNames.at(kError),
               .detail = kDetails.at(kError),
               .phase =
                   kParsed.error == ParseError::kCommand || kParsed.error == ParseError::kArgument
                       ? "INPUT"
                       : "ADMISSION"});
        return true;
    }
    foreground_ = kParsed.command.kind;
    dispatch(kParsed.command);
    return true;
}
void Engine::dispatch(const Command& command) {
    switch (command.kind) {
    case CommandKind::kIdentity:
        identity();
        return;
    case CommandKind::kStatus:
        status();
        return;
    case CommandKind::kParameters:
    case CommandKind::kHostTimeout:
    case CommandKind::kProbePeriod:
        settings(command);
        return;
    case CommandKind::kOpen:
        open(static_cast<std::uint8_t>(command.argument));
        return;
    case CommandKind::kSelect:
        select(static_cast<std::uint8_t>(command.argument));
        return;
    case CommandKind::kExchange:
    case CommandKind::kSend:
        payload(command);
        return;
    case CommandKind::kReceive:
        receive();
        return;
    case CommandKind::kDone:
        done();
        return;
    case CommandKind::kProbe:
        probe();
        return;
    case CommandKind::kClose:
    case CommandKind::kCloseAll:
    case CommandKind::kReset:
        close(command.kind != CommandKind::kClose, command.kind == CommandKind::kReset);
        return;
    default:
        error({.name = "SYNTAX", .detail = "COMMAND", .phase = "INPUT"});
    }
}
bool Engine::configure_parameters(const Command& command) {
    Parameters candidate = local_;
    if (command.setter) {
        candidate.set_tuple(command.argument);
    }
    if (!candidate.valid()) {
        error({.name = "RANGE", .detail = "PARAMETER"});
        return false;
    }
    local_ = candidate;
    append("TP:PARAM,BS=");
    hex(local_.block_size(), kByteHexDigits);
    append(",T1=");
    hex(local_.t1_code(), kByteHexDigits);
    append(",T3=");
    hex(local_.t3_code(), kByteHexDigits);
    return true;
}
void Engine::settings(const Command& command) {
    if (command.kind == CommandKind::kParameters) {
        if (!configure_parameters(command)) {
            return;
        }
    } else if (command.kind == CommandKind::kHostTimeout) {
        if (command.setter) {
            host_wait_ = static_cast<std::uint16_t>(command.argument);
        }
        append("TP:TO,MS=");
        hex(host_wait_, kWordHexDigits);
    } else {
        probe_period_ = static_cast<std::uint16_t>(command.argument);
        for (auto& channel : channels_) {
            channel.last_activity = clock_->now_us();
        }
        append("TP:K,PERIOD=");
        hex(probe_period_, kWordHexDigits);
    }
    append("\r");
    ok();
}
}
