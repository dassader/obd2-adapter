#include "response_settings.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
Execution legacy_timeout(std::string_view argument, State& state, Replies& replies) {
    constexpr std::size_t kHexByteDigits = 2;
    const auto kTicks = hex_number(argument);
    if (argument.size() != kHexByteDigits || !kTicks) {
        return answer(replies, ReplyKind::kError, "?");
    }
    state.response_timer_source = ResponseTimerSource::kLegacy;

    state.response_timeout_us =
        *kTicks == 0 ? kDefaultResponseTimeoutUs : std::uint64_t{*kTicks} * kLegacyResponseTickUs;
    return answer(replies, ReplyKind::kOk, "OK");
}
Execution decimal_timeout(std::string_view argument, State& state, Replies& replies) {
    const auto kMillis = decimal_number(argument);
    if (!kMillis || *kMillis > std::numeric_limits<std::uint16_t>::max()) {
        return answer(replies, ReplyKind::kError, "?");
    }
    constexpr std::uint64_t kMicrosPerMillisecond = 1000;
    state.response_timer_source = ResponseTimerSource::kMilliseconds;
    state.response_timeout_us = std::uint64_t{*kMillis} * kMicrosPerMillisecond;
    return answer(replies, ReplyKind::kOk, "OK");
}
std::optional<Execution> apply_multiplier(std::string_view command, State& state,
                                          Replies& replies) {
    if (command == "ATCTM1" || command == "ATCTM5") {
        state.can_timeout_multiplier = command == "ATCTM1" ? CanTimeoutMultiplier::kTimesOne
                                                           : CanTimeoutMultiplier::kTimesFive;
        return answer(replies, ReplyKind::kOk, "OK");
    }

    if (command == "ATJTM1" || command == "ATJTM5") {
        state.j1939_timeout_multiplier = command == "ATJTM1" ? CanTimeoutMultiplier::kTimesOne
                                                             : CanTimeoutMultiplier::kTimesFive;
        return answer(replies, ReplyKind::kOk, "OK");
    }
    return std::nullopt;
}

}
std::optional<Execution> apply_response_setting(std::string_view command, State& state,
                                                Replies& replies) {
    if (command == "ATAT0" || command == "ATAT1" || command == "ATAT2") {

        state.adaptive_timing = static_cast<AdaptiveTiming>(command.back() - '0');
        return answer(replies, ReplyKind::kOk, "OK");
    }
    if (const auto kMultiplier = apply_multiplier(command, state, replies)) {
        return kMultiplier;
    }
    constexpr std::string_view kLegacyPrefix = "ATST";
    constexpr std::string_view kDecimalPrefix = "STPTO";
    if (command.starts_with(kLegacyPrefix)) {
        return legacy_timeout(command.substr(kLegacyPrefix.size()), state, replies);
    }

    if (command.starts_with(kDecimalPrefix) && !command.starts_with("STPTOT")) {
        return decimal_timeout(command.substr(kDecimalPrefix.size()), state, replies);
    }
    return std::nullopt;
}
}
