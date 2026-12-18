#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "initialization_commands.hpp"
#include "protocol_commands.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::size_t kProtocolByteDigits = 2;
constexpr std::size_t kProtocolBArgumentDigits = 4;
constexpr std::uint8_t kMaximumUserDivisor = 0x20;
}
Execution ProtocolCommands::set_protocol_b(std::string_view argument) {
    if (argument.size() != kProtocolBArgumentDigits) {
        return answer(ReplyKind::kError, "?");
    }
    const auto kOptions = hex_number(argument.substr(0, kProtocolByteDigits));
    const auto kDivisor = hex_number(argument.substr(kProtocolByteDigits, kProtocolByteDigits));
    if (!kOptions || !kDivisor || *kDivisor == 0 || *kDivisor > kMaximumUserDivisor) {
        return answer(ReplyKind::kError, "?");
    }
    state_->pending_user_bitrate_override = false;
    state_->user1_options = static_cast<std::uint8_t>(*kOptions);
    state_->user1_divisor = static_cast<std::uint8_t>(*kDivisor);
    state_->user_profile_dirty =
        state_->protocol && state_->protocol->preset.id == NativePreset::kUser1;
    return answer(ReplyKind::kOk, "OK");
}
Execution Interpreter::select_native(std::uint32_t number, Replies& replies) {
    const auto kPreset = native_preset(number);
    if (!kPreset || bus_ == nullptr) {
        return {.kind = ReplyKind::kError, .delivered = replies.write(ReplyKind::kError, "?")};
    }
    if (const auto kFailed = prepare_native_bus(*kPreset, replies)) {
        return *kFailed;
    }
    std::optional<can::Timing> timing;
    if (kPreset->default_bitrate) {
        timing = can::nearest_timing(bus_->clock_hz(), *kPreset->default_bitrate);
        if (!timing) {
            return {.kind = ReplyKind::kError,
                    .delivered = replies.write(ReplyKind::kError, "CAN ERROR")};
        }
    }
    state_.protocol =
        SelectedProtocol{.preset = *kPreset,
                         .options = timing ? can::BusOptions{.timing = *timing} : can::BusOptions{},
                         .timing_configured = timing.has_value(),
                         .origin = ProtocolOrigin::kNative};
    state_.protocol_selection = ProtocolSelection::kFixed;
    state_.automatic_start.reset();
    state_.unsupported_protocol.reset();
    state_.protocol_to_remember.reset();
    state_.hardware_filter = HardwareFilter{};
    state_.automatic_filtering = state_.automatic_filtering_requested;
    install_user_selection_defaults(state_);
    clear_initialization(state_);
    filter_reopen_pending_ = false;
    return {.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
void ProtocolCommands::update_user_bitrate(bool pending, bool was_open) {
    if (pending) {
        if (was_open) {
            install_user_selection_defaults(*state_);
            state_->user_profile_dirty = false;
        }
        state_->pending_user_bitrate_override = !was_open;
    }
}
Execution ProtocolCommands::set_bitrate(std::string_view argument) {
    const auto kRequested = decimal_number(argument);
    if (!kRequested || !state_->protocol || bus_ == nullptr) {
        return answer(ReplyKind::kError, "?");
    }

    const bool kPendingUser =
        state_->user_profile_dirty && state_->protocol->preset.id == NativePreset::kUser1;
    const auto kPreview = preview_user_selection(*state_, bus_->clock_hz());
    if (!kPreview) {
        return answer(ReplyKind::kError, "?");
    }
    const bool kWasOpen = bus_->is_open();
    const auto kTiming = can::nearest_timing(bus_->clock_hz(), *kRequested);
    if (!kTiming) {
        return answer(ReplyKind::kError, "CAN ERROR");
    }
    SelectedProtocol next = kWasOpen ? *kPreview : *state_->protocol;
    next.options.timing = *kTiming;
    next.preset.display_bitrate.reset();
    next.timing_configured = true;
    const auto kOptions = with_hardware_acceptance(state_->hardware_filter,
                                                   next.preset.receive_id_width, next.options);
    if (kWasOpen &&
        (bus_->close() != can::BusResult::kOk || bus_->open(kOptions) != can::BusResult::kOk)) {
        return answer(ReplyKind::kError, "CAN ERROR");
    }
    state_->protocol = next;
    update_user_bitrate(kPendingUser, kWasOpen);
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
}
