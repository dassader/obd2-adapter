#include "pair_commands.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/replies.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
Execution answer(Replies& replies, bool accepted, std::string_view text) {
    const auto kKind = accepted ? ReplyKind::kOk : ReplyKind::kError;
    return {.kind = kKind, .delivered = replies.write(kKind, text)};
}
}
std::optional<Execution> apply_pair_command(std::string_view command, FlowPairList& pairs,
                                            Replies& replies) {
    if (command == "STCFCPC") {
        pairs.clear();
        return answer(replies, true, "OK");
    }
    constexpr std::string_view kPrefix = "STCFCPA";
    if (!command.starts_with(kPrefix)) {
        return std::nullopt;
    }
    const auto kArgument = command.substr(kPrefix.size());

    const auto kPair = flow_pair(kArgument);
    if (!kPair) {
        return answer(replies, false, "?");
    }
    if (pairs.add(*kPair) == PairInsert::kOutOfMemory) {
        return answer(replies, false, "OUT OF MEMORY");
    }
    return answer(replies, true, "OK");
}
}
