#include "compatibility_commands.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {

constexpr std::array kNoops{std::string_view{"ATFE"}, std::string_view{"ATSS"}};
}
std::optional<Execution> apply_compatibility(std::string_view command, Replies& replies) {
    if (command == "ATBD") {

        constexpr std::string_view kZeroDump = "00 00 00 00 00 00 00 00 00 00 00 00 00 ";
        return Execution{.kind = ReplyKind::kData,
                         .delivered = replies.write(ReplyKind::kData, kZeroDump)};
    }
    if (std::ranges::find(kNoops, command) == kNoops.end()) {
        return std::nullopt;
    }
    return Execution{.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}
