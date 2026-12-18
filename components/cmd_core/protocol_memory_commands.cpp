#include "protocol_memory_commands.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
Execution ok(Replies& replies) {
    return {.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}

std::optional<Execution> apply_protocol_memory_command(std::string_view command, State& state,
                                                       Replies& replies) {
    if (command == "ATM0") {
        state.protocol_memory = false;
        return ok(replies);
    }
    if (command == "ATM1") {
        state.protocol_memory = true;
        return ok(replies);
    }
    return std::nullopt;
}
}
