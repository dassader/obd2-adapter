#include "tester_address_commands.hpp"

#include "cmd_core/addressing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::size_t kAddressDigits = 2;
constexpr std::uint32_t kKeepHighBytes = 0xFFFFFF00;

Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
std::optional<std::uint8_t> address_argument(std::string_view argument) {
    if (argument.size() != kAddressDigits) {
        return std::nullopt;
    }
    const auto kValue = hex_number(argument);
    return kValue ? std::optional{static_cast<std::uint8_t>(*kValue)} : std::nullopt;
}
bool native_normal_extended_iso(const State& state) {
    return state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp &&
           state.protocol->preset.extended && state.addressing.format == AddressFormat::kNormal;
}
Execution set_tester(std::string_view argument, State& state, Replies& replies) {
    const auto kAddress = address_argument(argument);
    if (!kAddress) {
        return answer(replies, ReplyKind::kError, "?");
    }
    state.tester_address = *kAddress;
    state.tester_address_set = true;

    apply_tester_source_address(state);

    if (native_normal_extended_iso(state)) {
        refresh_default_iso_flow_filter(state);
    }
    return answer(replies, ReplyKind::kOk, "OK");
}
Execution set_receive_override(std::string_view argument, State& state, Replies& replies) {
    const auto kAddress = address_argument(argument);
    if (!kAddress) {
        return answer(replies, ReplyKind::kError, "?");
    }

    state.receive_address_override = kAddress;
    return answer(replies, ReplyKind::kOk, "OK");
}
}
void apply_tester_source_address(State& state) {
    if (!state.tester_address_set || !native_normal_extended_iso(state) || !state.transmit.low24) {
        return;
    }

    const auto kBase = *state.transmit.low24;
    state.transmit.low24 =
        (kBase & kKeepHighBytes) | static_cast<std::uint32_t>(state.tester_address);
}
std::optional<Execution> apply_tester_address(std::string_view command, State& state,
                                              Replies& replies) {
    constexpr std::string_view kTesterPrefix = "ATTA";
    if (command.starts_with(kTesterPrefix)) {
        return set_tester(command.substr(kTesterPrefix.size()), state, replies);
    }
    constexpr std::string_view kReceivePrefix = "ATCER";
    if (command.starts_with(kReceivePrefix)) {
        return set_receive_override(command.substr(kReceivePrefix.size()), state, replies);
    }
    return std::nullopt;
}
}
