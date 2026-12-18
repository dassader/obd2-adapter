#include "header_commands.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/transmit.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::string_view kHeaderPrefix = "ATSH";
constexpr std::string_view kPriorityPrefix = "ATCP";
constexpr std::size_t kPriorityDigits = 2;
constexpr std::size_t kShortDigits = 3;
constexpr std::size_t kHeaderDigits = 6;
constexpr std::size_t kCompleteDigits = 8;
}
std::optional<Execution> apply_header(std::string_view command, TransmitHeader& header,
                                      Replies& replies) {
    if (command.starts_with(kPriorityPrefix)) {
        const auto kArgument = command.substr(kPriorityPrefix.size());
        const auto kValue = hex_number(kArgument);
        if (!kValue || kArgument.size() != kPriorityDigits) {
            return Execution{.kind = ReplyKind::kError,
                             .delivered = replies.write(ReplyKind::kError, "?")};
        }

        header.priority = static_cast<std::uint8_t>(*kValue & kPriorityMask);
        return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
    }
    if (!command.starts_with(kHeaderPrefix)) {
        return std::nullopt;
    }
    const auto kArgument = command.substr(kHeaderPrefix.size());
    const auto kValue = hex_number(kArgument);
    if (!kValue || (kArgument.size() != kShortDigits && kArgument.size() != kHeaderDigits &&
                    kArgument.size() != kCompleteDigits)) {
        return Execution{.kind = ReplyKind::kError,
                         .delivered = replies.write(ReplyKind::kError, "?")};
    }

    TransmitHeader next = header;
    next.low24 =
        *kValue & (kArgument.size() == kShortDigits ? can::kStandardIdMask : kHeaderDataMask);
    if (kArgument.size() == kCompleteDigits) {
        next.priority = static_cast<std::uint8_t>((*kValue >> kPriorityShift) & kPriorityMask);
    }
    header = next;
    return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}
