#include "protocol_commands.hpp"

#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "can_status.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "initialization_commands.hpp"
#include "transport_routes.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::string_view kBitratePrefix = "STPBR";
constexpr std::size_t kAtCommandPrefixLength = 4;
}
Execution ProtocolCommands::answer(ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies_->write(kind, text)};
}
std::optional<Execution> ProtocolCommands::close_attached_bus() {

    if (bus_ != nullptr && bus_->close() != can::BusResult::kOk) {
        return answer(ReplyKind::kError, "CAN ERROR");
    }
    return std::nullopt;
}
std::optional<Execution> ProtocolCommands::open_selection(bool pending_user) {
    const bool kWasOpen = bus_->is_open();

    const auto kNext = preview_user_selection(*state_, bus_->clock_hz());
    if (!kNext) {
        return answer(ReplyKind::kError, "?");
    }
    const auto kOptions = with_hardware_acceptance(state_->hardware_filter,
                                                   kNext->preset.receive_id_width, kNext->options);
    bus_->allow_iso_sharing(iso_routes(*state_).complete &&
                            kNext->preset.transport == CanTransport::kIsoTp &&
                            !kNext->preset.j1939_protocol && state_->can_auto_format);
    if (!bus_->compatible(kOptions)) {
        return answer(ReplyKind::kError, "BUS BUSY");
    }
    if (kWasOpen && bus_->close() != can::BusResult::kOk) {
        return answer(ReplyKind::kError, "CAN ERROR");
    }
    const auto kOpened = bus_->open(kOptions);
    if (kOpened != can::BusResult::kOk) {
        return answer(ReplyKind::kError,
                      kOpened == can::BusResult::kBusy ? "BUS BUSY" : "CAN ERROR");
    }
    state_->protocol = *kNext;
    if (pending_user) {
        install_user_selection_defaults(*state_);
        state_->user_profile_dirty = false;
        state_->pending_user_bitrate_override = false;
        clear_initialization(*state_);
    }

    return std::nullopt;
}
std::optional<Execution> ProtocolCommands::reserve_iso_routes(const ProtocolPreset& preset) {
    const auto kRoutes = iso_routes(*state_);
    if (!kRoutes.complete && bus_->has_companion()) {
        return answer(ReplyKind::kError, "BUFFER FULL");
    }
    const auto kCount = kRoutes.complete ? kRoutes.count : 0;
    bus_->allow_iso_sharing(kRoutes.complete && state_->can_auto_format &&
                            preset.transport == CanTransport::kIsoTp && !preset.j1939_protocol);
    const auto kReserved = bus_->configure_routes(std::span{kRoutes.routes}.first(kCount));
    if (kReserved != can::BusResult::kOk) {
        static_cast<void>(bus_->close());
        return answer(ReplyKind::kError,
                      kReserved == can::BusResult::kBusy ? "BUS BUSY" : "BUFFER FULL");
    }
    return std::nullopt;
}
Execution ProtocolCommands::open_protocol(bool bypass) {
    if (!state_->protocol || bus_ == nullptr || !state_->protocol->timing_configured) {
        return answer(ReplyKind::kError, "?");
    }
    const bool kPendingUser =
        state_->user_profile_dirty && state_->protocol->preset.id == NativePreset::kUser1;
    if (!bus_->is_open() || kPendingUser) {
        if (const auto kFailed = open_selection(kPendingUser)) {
            return *kFailed;
        }
    }
    if (const auto kFailed = reserve_iso_routes(state_->protocol->preset)) {
        return *kFailed;
    }
    if (bypass) {

        (void)bypass_initialization(*state_);
    }
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::close_protocol() {
    if (bus_ == nullptr) {
        return answer(ReplyKind::kError, "?");
    }
    if (bus_->close() != can::BusResult::kOk) {
        return answer(ReplyKind::kError, "CAN ERROR");
    }
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::set_transmit_timer(std::string_view argument) {
    const auto kValue = decimal_number(argument);

    if (!kValue || *kValue > std::numeric_limits<std::uint16_t>::max()) {
        return answer(ReplyKind::kError, "?");
    }
    state_->transmit_timeout_ms = kValue;
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::set_variable_dlc(bool enabled) {

    if (!state_->protocol) {
        return answer(ReplyKind::kError, "?");
    }
    state_->protocol->preset.variable_dlc = enabled;
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::read_value(ReadValue field) {
    if (!state_->protocol) {
        return answer(ReplyKind::kError, "?");
    }
    if (field == ReadValue::kActualBitrate && !state_->protocol->timing_configured) {
        return answer(ReplyKind::kError, "?");
    }
    const auto kValue = field == ReadValue::kPresetNumber
                            ? static_cast<std::uint32_t>(state_->protocol->preset.id)
                            : can::rounded_bitrate(state_->protocol->options.timing);
    return {.kind = ReplyKind::kData, .delivered = replies_->decimal(kValue)};
}
std::optional<Execution> ProtocolCommands::read_query(std::string_view command) {
    if (command == "ATCS") {
        return read_can_status(bus_, *replies_);
    }
    if (command != "STPR" && command != "STPBRR") {
        return std::nullopt;
    }
    return read_value(command == "STPR" ? ReadValue::kPresetNumber : ReadValue::kActualBitrate);
}
std::optional<Execution> ProtocolCommands::apply_options(std::string_view command) {
    if (command.starts_with("ATPB")) {
        return set_protocol_b(command.substr(kAtCommandPrefixLength));
    }
    if (command == "ATV0") {
        return set_variable_dlc(false);
    }
    if (command == "ATV1") {
        return set_variable_dlc(true);
    }
    constexpr std::string_view kTransmitTimer = "STPTOT";
    if (command.starts_with(kTransmitTimer)) {
        return set_transmit_timer(command.substr(kTransmitTimer.size()));
    }
    if (command == "STPO" || command == "ATBI") {
        return open_protocol(command == "ATBI");
    }

    return std::nullopt;
}
std::optional<Execution> ProtocolCommands::apply(std::string_view command) {
    if (const auto kAt = apply_at_protocol(command)) {
        return kAt;
    }
    if (const auto kOptions = apply_options(command)) {
        return kOptions;
    }
    if (const auto kRead = read_query(command)) {
        return kRead;
    }
    if (command.starts_with(kBitratePrefix)) {
        return set_bitrate(command.substr(kBitratePrefix.size()));
    }
    if (command != "ATPC") {
        return std::nullopt;
    }
    return close_protocol();
}
}
