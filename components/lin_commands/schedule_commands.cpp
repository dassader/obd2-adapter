#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "command_reply.hpp"
#include "lin_core/frame.hpp"
#include "lin_runtime/runtime.hpp"
#include "parse_frame.hpp"
#include "schedule_query.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>

namespace obd2::lin {
namespace {
std::optional<std::uint32_t> milliseconds(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    const auto* end = std::to_address(text.end());
    std::uint32_t value{};
    const auto kResult = std::from_chars(std::to_address(text.begin()), end, value);
    if (kResult.ec != std::errc{} || kResult.ptr != end) {
        return std::nullopt;
    }
    return value;
}
std::string_view add(Runtime& port, std::string_view args, bool publish) {
    const auto kComma = args.find(',');
    if (kComma == std::string_view::npos) {
        return "?";
    }
    const auto kPeriod = milliseconds(args.substr(0, kComma));
    const auto kFrame = parse_frame(args.substr(kComma + 1), Role::kMaster, publish);
    if (!kPeriod || *kPeriod == 0 || !kFrame) {
        return "?";
    }
    port.set_poll({.frame = *kFrame, .period_ms = *kPeriod, .phase_ms = std::nullopt});
    return "OK";
}
std::string_view phase(Runtime& port, std::string_view args) {
    const auto kComma = args.find(',');
    const auto kId = identifier(args.substr(0, kComma));
    if (!kId || kComma == std::string_view::npos) {
        return "?";
    }
    const auto kOffset = milliseconds(args.substr(kComma + 1));
    auto entry = port.poll_for(*kId);
    if (!kOffset || *kOffset >= entry.period_ms) {
        return "?";
    }
    entry.phase_ms = kOffset;
    port.set_poll(entry);
    return "OK";
}
std::string_view update(Runtime& port, std::string_view args) {
    if (args.find(',') != args.rfind(',')) {
        return "?";
    }
    const auto kFrame = parse_frame(args, Role::kMaster, true);
    return kFrame && port.update_poll(*kFrame) ? "OK" : "?";
}
enum class Action : std::uint8_t {
    kAdd,
    kWrite,
    kPhase,
    kUpdate,
    kStats,
    kDelete,
    kClear,
    kStart,
    kStop,
    kList,
    kRead
};
struct Verb {
    std::string_view name;
    Action action;
    bool arguments{};
};
constexpr std::array kVerbs{Verb{.name = "LTMADD", .action = Action::kAdd, .arguments = true},
                            Verb{.name = "LTMWADD", .action = Action::kWrite, .arguments = true},
                            Verb{.name = "LTMPHASE", .action = Action::kPhase, .arguments = true},
                            Verb{.name = "LTMUPDATE", .action = Action::kUpdate, .arguments = true},
                            Verb{.name = "LTMSTAT", .action = Action::kStats, .arguments = true},
                            Verb{.name = "LTMDEL", .action = Action::kDelete, .arguments = true},
                            Verb{.name = "LTMCLEAR", .action = Action::kClear},
                            Verb{.name = "LTMSTART", .action = Action::kStart},
                            Verb{.name = "LTMSTOP", .action = Action::kStop},
                            Verb{.name = "LTMLIST", .action = Action::kList},
                            Verb{.name = "LTMQ", .action = Action::kRead, .arguments = true}};
std::string_view edit(Runtime& port, Action action, std::string_view args) {
    if (port.polling()) {
        return "BUS BUSY";
    }
    if (action == Action::kAdd || action == Action::kWrite) {
        return add(port, args, action == Action::kWrite);
    }
    if (action == Action::kPhase) {
        return phase(port, args);
    }
    if (action == Action::kClear) {
        port.clear_schedule();
        return "OK";
    }
    const auto kId = identifier(args);
    if (!kId) {
        return "?";
    }
    port.remove_poll(*kId);
    return "OK";
}
cmd::Execution execute(Runtime& port, Action action, std::string_view args, cmd::Replies& replies) {
    if (port.role() != Role::kMaster) {
        return reply(replies, "WRONG ROLE");
    }
    switch (action) {
    case Action::kStart:
        return reply(replies, port.start_polling());
    case Action::kStop:
        port.stop_polling();
        return reply(replies, "OK");
    case Action::kList:
        return list_polls(port, replies);
    case Action::kRead:
        return read_results(port, args, replies);
    case Action::kStats:
        return read_stats(port, args, replies);
    case Action::kUpdate:
        return reply(replies, update(port, args));
    case Action::kPhase:
    case Action::kWrite:
    case Action::kAdd:
    case Action::kDelete:
    case Action::kClear:
        return reply(replies, edit(port, action, args));
    default:
        return reply(replies, "?");
    }
}
}
std::optional<cmd::Execution> schedule_command(Runtime& port, std::string_view token,
                                               cmd::Replies& replies) {
    for (const auto& verb : kVerbs) {
        if (token == verb.name || (verb.arguments && token.starts_with(verb.name))) {
            return execute(port, verb.action, token.substr(verb.name.size()), replies);
        }
    }
    return std::nullopt;
}
}
