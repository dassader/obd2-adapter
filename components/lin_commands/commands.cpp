#include "lin_commands/commands.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "command_reply.hpp"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "lin_runtime/runtime.hpp"
#include "parse_frame.hpp"
#include "schedule_query.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::lin {
namespace {
cmd::Execution info(Runtime& port, cmd::Replies& replies) {
    cmd::FrameText text;
    text.append("LT1 ");
    switch (port.role()) {
    case Role::kMaster:
        text.append("MASTER ");
        break;
    case Role::kSlave:
        text.append("SLAVE ");
        break;
    case Role::kClosed:
    default:
        text.append("CLOSED ");
        break;
    }
    decimal(text, port.baud());
    return data(replies, text);
}
struct Operation {
    std::string_view prefix;
    Role role;
    bool publish;
};
cmd::Execution frame_command(Runtime& port, std::string_view args, const Operation& op,
                             cmd::Replies& replies) {
    auto frame = parse_frame(args, op.role, op.publish);
    if (!frame) {
        return reply(replies, "?");
    }
    if (op.role != port.role()) {
        return reply(replies, "WRONG ROLE");
    }
    if (op.role == Role::kSlave) {
        port.driver().register_frame(*frame);
        return reply(replies, "OK");
    }
    if (port.polling()) {
        return reply(replies, "BUS BUSY");
    }
    const auto kResult = message(port.driver().transfer(*frame));
    return !op.publish && kResult == "OK" ? payload(replies, *frame, false)
                                          : reply(replies, kResult);
}
cmd::Execution open_command(Runtime& port, Connection connection, std::string_view token,
                            cmd::Replies& replies) {
    constexpr std::size_t kPrefix = 3;
    const auto kRole = token.starts_with("LTM") ? Role::kMaster : Role::kSlave;
    token.remove_prefix(kPrefix);
    const auto kBaud =
        token.empty() ? std::optional<std::uint32_t>{kDefaultBaud} : cmd::decimal_number(token);
    if (!kBaud) {
        return reply(replies, "?");
    }
    return reply(replies, port.open(kRole, *kBaud, connection));
}
cmd::Execution pop(Runtime& port, cmd::Replies& replies) {
    if (port.role() != Role::kSlave) {
        return reply(replies, "WRONG ROLE");
    }
    const auto kFrame = port.driver().dequeue();
    return kFrame ? payload(replies, *kFrame, true) : reply(replies, "NO DATA");
}
cmd::Execution erase(Runtime& port, std::string_view args, cmd::Replies& replies) {
    const auto kId = identifier(args);
    if (!kId) {
        return reply(replies, "?");
    }
    if (port.role() != Role::kSlave) {
        return reply(replies, "WRONG ROLE");
    }
    port.driver().register_frame({.id = *kId});
    return reply(replies, "OK");
}
constexpr std::array kFrames{Operation{.prefix = "LTW", .role = Role::kMaster, .publish = true},
                             Operation{.prefix = "LTR", .role = Role::kMaster, .publish = false},
                             Operation{.prefix = "LTSP", .role = Role::kSlave, .publish = true},
                             Operation{.prefix = "LTSR", .role = Role::kSlave, .publish = false}};
}
cmd::Execution command(Runtime& port, Connection connection, std::string_view token,
                       cmd::Replies& replies) {
    if (token == "LTI") {
        return info(port, replies);
    }
    if (token == "LTC") {
        port.close();
        return reply(replies, "OK");
    }
    if (token == "LTQ") {
        return pop(port, replies);
    }
    constexpr std::string_view kDelete = "LTSD";
    if (token.starts_with(kDelete)) {
        return erase(port, token.substr(kDelete.size()), replies);
    }
    for (const auto& operation : kFrames) {
        if (token.starts_with(operation.prefix)) {
            return frame_command(port, token.substr(operation.prefix.size()), operation, replies);
        }
    }
    if (auto result = schedule_command(port, token, replies)) {
        return *result;
    }
    if (token.starts_with("LTM")) {
        return open_command(port, connection, token, replies);
    }
    if (token.starts_with("LTS")) {
        return open_command(port, connection, token, replies);
    }
    return reply(replies, "?");
}
}
