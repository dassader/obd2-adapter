#include "address_commands.hpp"

#include "cmd_core/addressing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "tester_address_commands.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
std::optional<CanAddressing> native_format(std::string_view argument) {
    if (argument == "0") {
        return CanAddressing{};
    }
    constexpr std::size_t kAddressedArgumentSize = 4;
    if (argument.size() != kAddressedArgumentSize || argument.at(1) != ',' ||
        (argument.front() != '1' && argument.front() != '2')) {
        return std::nullopt;
    }
    const auto kAddress = hex_number(argument.substr(2));
    if (!kAddress) {
        return std::nullopt;
    }
    return CanAddressing{.format = argument.front() == '1' ? AddressFormat::kExtended
                                                           : AddressFormat::kMixed,
                         .target = static_cast<std::uint8_t>(*kAddress)};
}
std::optional<CanAddressing> legacy_format(std::string_view argument) {
    if (argument.empty()) {
        return CanAddressing{};
    }
    constexpr std::size_t kByteDigits = 2;
    const auto kAddress = argument.size() == kByteDigits ? hex_number(argument) : std::nullopt;
    if (!kAddress) {
        return std::nullopt;
    }
    return CanAddressing{.format = AddressFormat::kExtended,
                         .target = static_cast<std::uint8_t>(*kAddress),
                         .origin = AddressingOrigin::kAtCea};
}
Execution install(std::optional<CanAddressing> next, State& state, bool legacy, Replies& replies) {
    const auto kKind = next ? ReplyKind::kOk : ReplyKind::kError;
    if (next) {
        state.addressing = *next;
        if (!legacy) {

            state.flow_pairs.clear();
        }

        if (legacy) {
            state.receive_address_override.reset();
        }

        apply_tester_source_address(state);
        refresh_default_iso_flow_filter(state);
    }
    return {.kind = kKind, .delivered = replies.write(kKind, next ? "OK" : "?")};
}
}
std::optional<Execution> apply_address_command(std::string_view command, State& state,
                                               Replies& replies) {
    constexpr std::string_view kLegacyPrefix = "ATCEA";
    if (command.starts_with(kLegacyPrefix)) {
        return install(legacy_format(command.substr(kLegacyPrefix.size())), state, true, replies);
    }
    constexpr std::string_view kNativePrefix = "STCAF";

    if (!command.starts_with(kNativePrefix)) {
        return std::nullopt;
    }
    return install(native_format(command.substr(kNativePrefix.size())), state, false, replies);
}
}
