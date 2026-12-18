#include "transport_settings.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
namespace obd2::cmd {
namespace {
constexpr std::uint64_t kMicrosPerMillisecond = 1000;

constexpr std::uint64_t kMaximumMilliseconds =
    std::numeric_limits<std::uint64_t>::max() / kMicrosPerMillisecond;
std::optional<std::uint64_t> decimal_milliseconds(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    constexpr std::uint64_t kBase = 10;
    std::uint64_t value = 0;
    for (const char kByte : text) {
        if (kByte < '0' || kByte > '9') {
            return std::nullopt;
        }
        const auto kDigit = static_cast<std::uint64_t>(kByte - '0');
        if (value > (kMaximumMilliseconds - kDigit) / kBase) {
            return std::nullopt;
        }
        value = (value * kBase) + kDigit;
    }
    return value;
}
std::optional<std::pair<std::uint64_t, std::uint64_t>> timeouts(std::string_view text) {
    const auto kComma = text.find(',');
    if (kComma == std::string_view::npos) {
        return std::nullopt;
    }
    const auto kFlow = decimal_milliseconds(text.substr(0, kComma));
    const auto kConsecutive = decimal_milliseconds(text.substr(kComma + 1));

    if (!kFlow || !kConsecutive || *kFlow == 0 || *kConsecutive == 0) {
        return std::nullopt;
    }
    return std::pair{*kFlow * kMicrosPerMillisecond, *kConsecutive * kMicrosPerMillisecond};
}
std::optional<std::uint64_t> request_interval(std::string_view text) {

    const auto kMillis = decimal_number(text);
    if (!kMillis || *kMillis == 0 || *kMillis > std::numeric_limits<std::uint16_t>::max()) {
        return std::nullopt;
    }
    return std::uint64_t{*kMillis} * kMicrosPerMillisecond;
}
}
std::optional<Execution> apply_transport_setting(std::string_view command, State& state,
                                                 Replies& replies) {
    constexpr std::string_view kTimeoutPrefix = "STCTOR";
    if (command.starts_with(kTimeoutPrefix)) {
        const auto kTimeouts = timeouts(command.substr(kTimeoutPrefix.size()));
        if (!kTimeouts) {
            return Execution{.kind = ReplyKind::kError,
                             .delivered = replies.write(ReplyKind::kError, "?")};
        }
        state.flow_control_timeout_us = kTimeouts->first;
        state.consecutive_timeout_us = kTimeouts->second;
        return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
    }
    constexpr std::string_view kIntervalPrefix = "STPTRQ";
    if (!command.starts_with(kIntervalPrefix)) {
        return std::nullopt;
    }
    const auto kInterval = request_interval(command.substr(kIntervalPrefix.size()));
    if (!kInterval) {
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "?")};
    }
    state.request_interval_us = *kInterval;
    return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}
