#include "cmd_core/mixed_policy.hpp"

#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "transport_routes.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::uint32_t kSharedBitrate = 500000;
constexpr std::size_t kAtPrefix = 4;
constexpr std::size_t kBitratePrefix = 5;
constexpr std::size_t kNativePrefix = 3;
constexpr std::size_t kStandardDigits = 3;
constexpr std::size_t kPartialDigits = 6;
constexpr std::size_t kExtendedDigits = 8;
bool fixed_selection_allowed(std::string_view argument, const State& state) {
    if (argument == "6" || argument == "7") {
        return true;
    }
    if (argument != "B" && argument != "C") {
        return false;
    }
    const bool kFirst = argument == "B";
    const auto kPreset =
        user_can_preset(kFirst ? kAtUser1Protocol : kAtUser2Protocol,
                        {.options = kFirst ? state.user1_options : state.user2_options,
                         .divisor = kFirst ? state.user1_divisor : state.user2_divisor});
    return kPreset && kPreset->transport == CanTransport::kIsoTp && !kPreset->j1939_protocol &&
           kPreset->default_bitrate == kSharedBitrate;
}
bool compatible_selection(std::string_view token, const State& state) {
    if (token.starts_with("ATSP") || token.starts_with("ATTP")) {
        return fixed_selection_allowed(token.substr(kAtPrefix), state);
    }
    if (token.starts_with("STPBR") && token != "STPBRR") {
        return decimal_number(token.substr(kBitratePrefix)) == kSharedBitrate;
    }
    if (token.starts_with("STP") && token.size() > kNativePrefix &&
        token.at(kNativePrefix) >= '0' && token.at(kNativePrefix) <= '9') {
        return token == "STP33" || token == "STP34";
    }
    return true;
}
std::optional<can::Route> header_route(std::string_view text, const State& state) {
    const auto kId = hex_number(text);
    if (!kId || (text.size() != kStandardDigits && text.size() != kPartialDigits &&
                 text.size() != kExtendedDigits)) {
        return std::nullopt;
    }
    const bool kExtended =
        state.protocol ? state.protocol->preset.extended : text.size() == kExtendedDigits;
    const auto kPriority = text.size() == kExtendedDigits ? (*kId >> kPriorityShift) & kPriorityMask
                                                          : state.transmit.priority;
    const auto kLow =
        *kId & (text.size() == kStandardDigits ? can::kStandardIdMask : kHeaderDataMask);
    const auto kIdentifier =
        kExtended ? (kPriority << kPriorityShift) | kLow : *kId & can::kStandardIdMask;
    return can::Route{.id = kIdentifier, .extended = kExtended};
}
std::optional<can::Route> filter_route(std::string_view text, const State& state) {
    const auto kFilter = hardware_filter_address(text);
    if (!kFilter ||
        (kFilter->mask != can::kStandardIdMask && kFilter->mask != can::kExtendedIdMask)) {
        return std::nullopt;
    }
    const auto kId = kFilter->pattern & kFilter->mask;
    const bool kExtended = state.protocol
                               ? state.protocol->preset.extended || kId > can::kStandardIdMask
                               : text.size() == kExtendedDigits;
    if (kExtended && kFilter->mask != can::kExtendedIdMask) {
        return std::nullopt;
    }
    return can::Route{.id = kId, .extended = kExtended};
}
bool routes_conflict(const State& state, can::Bus& bus, RouteProposal proposal) {
    const auto kRoutes = iso_routes(state, proposal);
    if (!kRoutes.complete && bus.has_companion()) {
        return true;
    }
    return std::ranges::any_of(std::span{kRoutes.routes}.first(kRoutes.count),
                               [&bus](const auto& route) { return !bus.route_available(route); });
}
bool pair_conflicts(std::string_view token, const State& state, can::Bus& bus) {
    constexpr std::string_view kPair = "STCFCPA";
    if (token.starts_with(kPair)) {
        const auto kValue = flow_pair(token.substr(kPair.size()));
        return kValue && (!bus.route_available(
                              {.id = kValue->transmit.id, .extended = kValue->transmit.extended}) ||
                          !bus.route_available(
                              {.id = kValue->receive.id, .extended = kValue->receive.extended}) ||
                          routes_conflict(state, bus, {.pair = &*kValue}));
    }
    return false;
}
bool flow_header_conflicts(std::string_view token, const State& state, can::Bus& bus) {
    constexpr std::string_view kFlowHeader = "ATFCSH";
    if (token.starts_with(kFlowHeader)) {
        const auto kArgument = token.substr(kFlowHeader.size());
        const auto kValue = hex_number(kArgument);
        if (kValue &&
            (kArgument.size() == kStandardDigits || kArgument.size() == kExtendedDigits)) {
            auto control = state.flow_control;
            const bool kExtended = kArgument.size() == kExtendedDigits;
            control.header = FlowHeader{
                .id = *kValue & (kExtended ? can::kExtendedIdMask : can::kStandardIdMask),
                .extended = kExtended};
            return !bus.route_available({.id = control.header->id, .extended = kExtended}) ||
                   routes_conflict(state, bus, {.control = &control});
        }
    }
    return false;
}
bool opening_conflicts(const State& state, can::Bus& bus) {
    return bus.has_companion() && state.protocol &&
           (state.protocol->options.listen_only ||
            can::rounded_bitrate(state.protocol->options.timing) != kSharedBitrate);
}

}
bool mixed_configuration_conflicts(std::string_view token, const State& state, can::Bus& bus) {
    if (!bus.has_companion() && !bus.is_open()) {
        return false;
    }
    if (token.starts_with("ATSH")) {
        const auto kRoute = header_route(token.substr(kAtPrefix), state);
        return kRoute &&
               (!bus.route_available(*kRoute) || routes_conflict(state, bus, {.request = kRoute}));
    }
    if (token.starts_with("ATCRA")) {
        const auto kRoute = filter_route(token.substr(kBitratePrefix), state);
        return kRoute &&
               (!bus.route_available(*kRoute) || routes_conflict(state, bus, {.receive = kRoute}));
    }
    if (token == "STPO") {
        return opening_conflicts(state, bus);
    }
    return pair_conflicts(token, state, bus) || flow_header_conflicts(token, state, bus);
}
bool mixed_command_allowed(std::string_view token, const State& state) {
    constexpr std::array kDestructive{"ATZ",  "ATWS", "ATD",    "ATLP",  "STZ",
                                      "STSL", "STDI", "ATCSM1", "ATRTR", "ATMA",
                                      "STMA", "STMR", "STMM",   "ATSP0", "ATTP0"};
    if (std::ranges::find(kDestructive, token) != kDestructive.end() || token.starts_with("STM") ||
        token.starts_with("ATMR") || token.starts_with("ATMT") || token.starts_with("ATPB") ||
        token.starts_with("ATPP")) {
        return false;
    }
    if (!compatible_selection(token, state)) {
        return false;
    }
    if (!token.starts_with("AT") && !token.starts_with("ST")) {
        return state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp &&
               !state.protocol->preset.j1939_protocol && state.can_auto_format &&
               can::rounded_bitrate(state.protocol->options.timing) == kSharedBitrate;
    }
    return true;
}
}
