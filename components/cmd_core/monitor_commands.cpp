#include "monitor_commands.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "monitor_internal.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd::monitor {
namespace {
constexpr std::uint32_t kMaximumMonitorCount = 32767;
constexpr std::size_t kAddressDigits = 2;
constexpr std::string_view kStmCommand{"STM"};
constexpr std::string_view kStmaCommand{"STMA"};
constexpr std::string_view kAtmaCommand{"ATMA"};
constexpr std::string_view kAtmrCommand{"ATMR"};
constexpr std::string_view kAtmtCommand{"ATMT"};
constexpr j1939::Pgn kDm1Pgn{0x00FECA};
}
std::optional<MonitorPgn> parse_monitor_pgn(std::string_view argument) {
    constexpr std::size_t kShortPgnDigits = 4;
    constexpr std::size_t kLongPgnDigits = 6;
    constexpr std::size_t kCountDigits = 1;
    const auto kSize = argument.size();
    if (kSize == kShortPgnDigits || kSize == kLongPgnDigits) {
        const auto kPgn = j1939::parse_pgn(argument);
        if (!kPgn) {
            return std::nullopt;
        }
        return MonitorPgn{.filter = {.pgn = *kPgn, .target = std::nullopt}, .count = std::nullopt};
    }
    if (kSize != kShortPgnDigits + kCountDigits && kSize != kLongPgnDigits + kCountDigits) {
        return std::nullopt;
    }
    const auto kCount = hex_digit(argument.back());

    if (!kCount || *kCount == 0) {
        return std::nullopt;
    }
    const auto kPgn = j1939::parse_pgn(argument.substr(0, kSize - kCountDigits));
    if (!kPgn) {
        return std::nullopt;
    }
    return MonitorPgn{.filter = {.pgn = *kPgn, .target = std::nullopt},
                      .count = static_cast<std::uint16_t>(*kCount)};
}
Execution error(Replies& replies, std::string_view text, bool started) {
    return {.kind = ReplyKind::kError,
            .delivered = started ? replies.line(text) : replies.write(ReplyKind::kError, text)};
}
bool parse_monitor_count(std::string_view argument, std::optional<std::uint16_t>& maximum) {
    if (argument.empty()) {
        maximum.reset();
        return true;
    }
    const auto kValue = decimal_number(argument);
    if (!kValue || *kValue == 0 || *kValue > kMaximumMonitorCount) {
        return false;
    }
    maximum = static_cast<std::uint16_t>(*kValue);
    return true;
}
bool parse_monitor_address(std::string_view argument, std::uint8_t& address) {
    const auto kValue = hex_number(argument);
    if (argument.size() != kAddressDigits || !kValue) {
        return false;
    }
    address = static_cast<std::uint8_t>(*kValue);
    return true;
}
ParsedMonitorRequest parse_monitor_request(std::string_view command) {
    ParsedMonitorRequest parsed{.matched = true, .valid = true, .request = {}};
    if (command.starts_with(kStmaCommand)) {
        parsed.request.mode = MonitorMode::kAll;
        parsed.request.force_iso = true;
        parsed.valid =
            parse_monitor_count(command.substr(kStmaCommand.size()), parsed.request.maximum);
    } else if (command.starts_with(kStmCommand)) {
        parsed.request.mode = MonitorMode::kFiltered;
        parsed.valid =
            parse_monitor_count(command.substr(kStmCommand.size()), parsed.request.maximum);
    } else if (command.starts_with(kAtmaCommand)) {
        parsed.request.mode = MonitorMode::kAll;
        parsed.valid = command.size() == kAtmaCommand.size();
    } else if (command.starts_with(kAtmrCommand) || command.starts_with(kAtmtCommand)) {
        parsed.request.mode =
            command.starts_with(kAtmrCommand) ? MonitorMode::kReceiver : MonitorMode::kTransmitter;
        parsed.valid =
            parse_monitor_address(command.substr(kAtmrCommand.size()), parsed.request.address);
    } else {
        parsed.matched = false;
        parsed.valid = false;
    }
    return parsed;
}
Execution run_pgn_monitor(State& state, OperationContext context, Replies& replies,
                          const MonitorPgn& pgn) {
    if (context.bus == nullptr || context.control == nullptr) {
        return error(replies, "?");
    }
    const auto kPreview = preview_monitor_preset(state, context.bus->clock_hz());
    MonitorRequest request;
    request.mode = MonitorMode::kFiltered;
    if (!kPreview || !kPreview->protocol.preset.j1939_protocol ||
        !monitor_profile_supported(state, request, *kPreview, context.clock != nullptr)) {
        return error(replies, "?");
    }
    j1939::PgnFilterBank bank;
    if (!bank.add(pgn.filter)) {
        return error(replies, "OUT OF MEMORY");
    }
    request.pgn_filters = &bank;
    request.pgn_only = true;
    return CanMonitor{state, request, context, replies}.run(pgn.count);
}
std::optional<Execution> apply_j1939_monitor_command(std::string_view command, State& state,
                                                     OperationContext context, Replies& replies) {
    if (command == "ATDM1") {
        return run_pgn_monitor(
            state, context, replies,
            {.filter = {.pgn = kDm1Pgn, .target = std::nullopt}, .count = std::nullopt});
    }
    constexpr std::string_view kMpPrefix = "ATMP";
    if (!command.starts_with(kMpPrefix)) {
        return std::nullopt;
    }
    const auto kParsed = parse_monitor_pgn(command.substr(kMpPrefix.size()));
    if (!kParsed) {
        return error(replies, "?");
    }
    return run_pgn_monitor(state, context, replies, *kParsed);
}
}
namespace obd2::cmd {
std::optional<Execution> apply_monitor(std::string_view command, State& state,
                                       OperationContext context, Replies& replies) {
    using namespace monitor;
    const auto kPgnCommand = apply_j1939_monitor_command(command, state, context, replies);
    if (kPgnCommand) {
        return kPgnCommand;
    }
    const auto kParsed = parse_monitor_request(command);
    if (!kParsed.matched) {
        return std::nullopt;
    }
    if (!kParsed.valid || !monitor_entry_ready(state, kParsed.request, context)) {
        return error(replies, "?");
    }
    return CanMonitor{state, kParsed.request, context, replies}.run(kParsed.request.maximum);
}
}
