#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "config_core/protocol_store.hpp"
#include "initialization_commands.hpp"
#include "protocol_commands.hpp"
#include "transport_routes.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {

std::optional<Execution>
ProtocolCommands::prepare_fixed_selection(AtSelectionRequest request,
                                          const std::optional<ProtocolPreset>& preset) {
    if (!preset || !preset->default_bitrate || bus_ == nullptr) {
        return answer(ReplyKind::kError, "?");
    }
    const auto kTiming = can::nearest_timing(bus_->clock_hz(), *preset->default_bitrate);
    if (!kTiming) {
        return answer(ReplyKind::kError, "CAN ERROR");
    }
    if (const auto kFailed = close_attached_bus()) {
        return kFailed;
    }
    if (request.save && (store_ == nullptr ||
                         store_->store_protocol({.number = request.number, .automatic = false}) !=
                             config::ProtocolWriteResult::kStored)) {
        return answer(ReplyKind::kError, "?");
    }

    state_->protocol = SelectedProtocol{
        .preset = *preset, .options = {.timing = *kTiming}, .origin = ProtocolOrigin::kAt};
    state_->protocol_selection = ProtocolSelection::kFixed;
    state_->automatic_start.reset();
    state_->unsupported_protocol.reset();
    return std::nullopt;
}
Execution ProtocolCommands::select_at_fixed(AtSelectionRequest request) {
    const auto kPreset = at_can_preset(request.number);
    if (const auto kFailed = prepare_fixed_selection(request, kPreset)) {
        return *kFailed;
    }
    install_iso_selection_defaults(*state_);
    if (request.save) {
        state_->protocol_to_remember.reset();
    } else {
        state_->protocol_to_remember =
            config::ProtocolRecord{.number = request.number, .automatic = false};
    }
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::select_legacy_j1939(bool save) {
    const AtSelectionRequest kRequest{.number = kAtJ1939Protocol, .save = save};
    if (const auto kFailed = prepare_fixed_selection(kRequest, legacy_j1939_atsp_preset())) {
        return *kFailed;
    }
    if (save) {
        state_->protocol_to_remember.reset();
    } else {
        state_->protocol_to_remember =
            config::ProtocolRecord{.number = kAtJ1939Protocol, .automatic = false};
    }
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::select_user(AtSelectionRequest request) {
    const auto kOptions =
        request.number == kAtUser1Protocol ? state_->user1_options : state_->user2_options;
    const auto kDivisor =
        request.number == kAtUser1Protocol ? state_->user1_divisor : state_->user2_divisor;
    const auto kPreset =
        user_can_preset(request.number, UserCanOptions{.options = kOptions, .divisor = kDivisor});
    if (const auto kFailed = prepare_fixed_selection(request, kPreset)) {
        return *kFailed;
    }
    install_user_selection_defaults(*state_);
    if (request.save) {
        state_->protocol_to_remember.reset();
    } else {
        state_->protocol_to_remember =
            config::ProtocolRecord{.number = request.number, .automatic = false};
    }
    state_->user_profile_dirty = false;
    state_->pending_user_bitrate_override = false;
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::select_unsupported(AtSelectionRequest request) {
    if (const auto kFailed = close_attached_bus()) {
        return *kFailed;
    }
    if (request.save && (store_ == nullptr ||
                         store_->store_protocol({.number = request.number, .automatic = false}) !=
                             config::ProtocolWriteResult::kStored)) {
        return answer(ReplyKind::kError, "?");
    }
    state_->protocol.reset();
    state_->protocol_selection = ProtocolSelection::kFixed;
    state_->automatic_start.reset();
    state_->unsupported_protocol = request.number;
    state_->protocol_to_remember.reset();
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
}
