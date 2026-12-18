#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "config_core/protocol_store.hpp"
#include "initialization_commands.hpp"
#include "protocol_commands.hpp"
#include "transport_routes.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::size_t kAtCommandPrefixLength = 4;
constexpr std::size_t kSingleProtocolDigits = 1;
constexpr std::size_t kAFormProtocolDigits = 2;
constexpr std::uint8_t kFirstAtProtocol = 1;
constexpr std::uint8_t kLastAtProtocol = 0x0C;
}
std::optional<ProtocolCommands::AtSelection>
ProtocolCommands::at_automatic_start(std::string_view text) {
    const auto kNumber = text.front() == 'A' ? hex_number(text.substr(kSingleProtocolDigits))
                                             : hex_number(text.substr(0, kSingleProtocolDigits));
    if ((text.front() == 'A' || text.back() == 'A') && kNumber) {
        return AtSelection{.kind = AtSelectionKind::kAutomaticStart,
                           .number = static_cast<std::uint8_t>(*kNumber)};
    }
    return std::nullopt;
}
std::optional<ProtocolCommands::AtSelection> ProtocolCommands::at_selection(std::string_view text) {
    if (text == "0" || text == "A0" || text == "0A") {
        return AtSelection{.kind = AtSelectionKind::kAutomatic};
    }
    if (text == "00") {
        return AtSelection{.kind = AtSelectionKind::kAutomaticClear};
    }
    if (text.size() != kSingleProtocolDigits && text.size() != kAFormProtocolDigits) {
        return std::nullopt;
    }
    if (text.size() == kAFormProtocolDigits) {
        return at_automatic_start(text);
    }
    const auto kNumber = hex_number(text);
    return kNumber ? std::optional{AtSelection{.number = static_cast<std::uint8_t>(*kNumber)}}
                   : std::nullopt;
}
Execution ProtocolCommands::select_automatic(bool clear) {
    if (const auto kFailed = close_attached_bus()) {
        return *kFailed;
    }
    if (clear &&
        (store_ == nullptr || store_->clear_protocol() != config::ProtocolWriteResult::kStored)) {
        return answer(ReplyKind::kError, "?");
    }
    state_->protocol.reset();
    state_->protocol_selection = ProtocolSelection::kAutomatic;
    state_->automatic_start.reset();
    state_->unsupported_protocol.reset();
    state_->protocol_to_remember.reset();
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
Execution ProtocolCommands::select_automatic_start(AtSelectionRequest request) {
    if (const auto kFailed = close_attached_bus()) {
        return *kFailed;
    }
    if (request.save && (store_ == nullptr ||
                         store_->store_protocol({.number = request.number, .automatic = true}) !=
                             config::ProtocolWriteResult::kStored)) {
        return answer(ReplyKind::kError, "?");
    }
    state_->protocol.reset();
    state_->protocol_selection = ProtocolSelection::kAutomatic;
    state_->automatic_start = request.number;
    state_->unsupported_protocol.reset();
    if (request.save) {
        state_->protocol_to_remember.reset();
    } else {
        state_->protocol_to_remember =
            config::ProtocolRecord{.number = request.number, .automatic = true};
    }
    clear_initialization(*state_);
    return answer(ReplyKind::kOk, "OK");
}
std::optional<Execution> ProtocolCommands::apply_fixed_selection(AtSelectionRequest request) {
    if (request.number < kFirstAtProtocol || request.number > kLastAtProtocol) {
        return answer(ReplyKind::kError, "?");
    }
    if (request.number == kAtJ1939Protocol) {

        return select_legacy_j1939(request.save);
    }
    if (request.number == kAtUser1Protocol || request.number == kAtUser2Protocol) {

        return select_user(request);
    }

    if (request.number < kAtCan11At500K || request.number > kAtCan29At250K) {
        return select_unsupported(request);
    }
    return select_at_fixed(request);
}
std::optional<Execution>
ProtocolCommands::apply_automatic_start_selection(AtSelectionRequest request) {
    if (request.number < kFirstAtProtocol || request.number > kLastAtProtocol) {
        return answer(ReplyKind::kError, "?");
    }
    return select_automatic_start(request);
}
std::optional<Execution> ProtocolCommands::apply_at_protocol(std::string_view command) {
    const bool kSet = command.starts_with("ATSP");
    if (!kSet && !command.starts_with("ATTP")) {
        return std::nullopt;
    }
    const auto kSelection = at_selection(command.substr(kAtCommandPrefixLength));
    if (!kSelection) {
        return answer(ReplyKind::kError, "?");
    }
    const AtSelectionRequest kRequest{.number = kSelection->number, .save = kSet};
    if (kSelection->kind == AtSelectionKind::kFixed) {
        return apply_fixed_selection(kRequest);
    }
    if (kSelection->kind == AtSelectionKind::kAutomaticStart) {
        return apply_automatic_start_selection(kRequest);
    }
    const bool kClear = kSelection->kind == AtSelectionKind::kAutomaticClear;
    return select_automatic(kClear ? kSet : false);
}
}
