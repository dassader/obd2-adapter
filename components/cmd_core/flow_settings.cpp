#include "flow_settings.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "pair_commands.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
Execution reply(Replies& replies, bool accepted) {
    const auto kKind = accepted ? ReplyKind::kOk : ReplyKind::kError;
    return {.kind = kKind, .delivered = replies.write(kKind, accepted ? "OK" : "?")};
}
Execution set_data(std::string_view argument, FlowControl& control, Replies& replies) {
    constexpr std::size_t kDigitsPerByte = 2;
    if (argument.empty() || argument.size() % kDigitsPerByte != 0 ||
        argument.size() > kMaximumFlowDataBytes * kDigitsPerByte) {
        return reply(replies, false);
    }
    FlowData next;
    for (std::size_t offset = 0; offset < argument.size(); offset += kDigitsPerByte) {
        const auto kByte = hex_number(argument.substr(offset, kDigitsPerByte));
        if (!kByte) {
            return reply(replies, false);
        }
        next.bytes.at(next.size++) = static_cast<std::uint8_t>(*kByte);
    }
    control.data = next;
    return reply(replies, true);
}
Execution set_header(std::string_view argument, FlowControl& control, Replies& replies) {
    constexpr std::size_t kStandardDigits = 3;
    constexpr std::size_t kExtendedDigits = 8;
    const auto kId = hex_number(argument);
    if (!kId || (argument.size() != kStandardDigits && argument.size() != kExtendedDigits)) {
        return reply(replies, false);
    }
    const bool kExtended = argument.size() == kExtendedDigits;
    control.header =
        FlowHeader{.id = *kId & (kExtended ? can::kExtendedIdMask : can::kStandardIdMask),
                   .extended = kExtended};
    return reply(replies, true);
}
constexpr std::uint8_t kExtensionFirst = 8;
constexpr std::uint8_t kExtensionLast = 0xA;
std::optional<FlowMode> decoded_mode(std::uint8_t value) {
    if (value > static_cast<std::uint8_t>(FlowMode::kCustomData) &&
        (value < kExtensionFirst || value > kExtensionLast)) {
        return std::nullopt;
    }
    const auto kBase = value >= kExtensionFirst ? value - kExtensionFirst : value;
    return value == kExtensionLast ? FlowMode::kReceivedIdCustomData : static_cast<FlowMode>(kBase);
}
Execution set_mode(std::string_view argument, FlowControl& control, Replies& replies) {
    if (argument.size() != 1) {
        return reply(replies, false);
    }
    const auto kValue = hex_digit(argument.front());
    const auto kMode = kValue ? decoded_mode(*kValue) : std::nullopt;
    if (!kMode) {
        return reply(replies, false);
    }
    const bool kDataReady =
        control.data && control.data->size != 0 && control.data->size <= kMaximumFlowDataBytes;
    if (*kMode != FlowMode::kAutomatic &&
        (!kDataReady || (*kMode == FlowMode::kCustom && !control.header))) {
        return reply(replies, false);
    }
    control.mode = *kMode;
    control.every_frame = *kValue >= kExtensionFirst;
    return reply(replies, true);
}
}
std::optional<Execution> apply_flow_setting(std::string_view command, FlowControl& control,
                                            FlowPairList& pairs, Replies& replies) {
    if (const auto kPair = apply_pair_command(command, pairs, replies)) {
        return kPair;
    }
    if (command == "ATCFC1") {
        control.enabled = true;
        return reply(replies, true);
    }
    if (command == "ATCFC0") {
        control.enabled = false;
        return reply(replies, true);
    }
    constexpr std::string_view kModePrefix = "ATFCSM";
    if (command.starts_with(kModePrefix)) {
        return set_mode(command.substr(kModePrefix.size()), control, replies);
    }
    constexpr std::string_view kHeaderPrefix = "ATFCSH";
    if (command.starts_with(kHeaderPrefix)) {
        return set_header(command.substr(kHeaderPrefix.size()), control, replies);
    }
    constexpr std::string_view kDataPrefix = "ATFCSD";
    return command.starts_with(kDataPrefix)
               ? std::optional{set_data(command.substr(kDataPrefix.size()), control, replies)}
               : std::nullopt;
}
}
