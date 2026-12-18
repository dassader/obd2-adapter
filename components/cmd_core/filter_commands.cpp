#include "filter_commands.hpp"

#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
struct FilterCommand {
    std::string_view token;
    FilterList State::* bank;
};

constexpr std::array kClearCommands{
    FilterCommand{.token = "STFBC", .bank = &State::block_filters},
    FilterCommand{.token = "STFPC", .bank = &State::pass_filters},
    FilterCommand{.token = "STFFCC", .bank = &State::flow_filters},
};
constexpr std::array kAddCommands{
    FilterCommand{.token = "STFBA", .bank = &State::block_filters},
    FilterCommand{.token = "STFPA", .bank = &State::pass_filters},
    FilterCommand{.token = "STFFCA", .bank = &State::flow_filters},
};
Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
Execution set_transmitter_filter(std::string_view argument, State& state, Replies& replies) {
    if (argument.empty()) {
        state.transmitter_filter.reset();
        return answer(replies, ReplyKind::kOk, "OK");
    }
    constexpr std::size_t kHexDigitsPerByte = 2;
    const auto kByte = hex_number(argument);
    if (argument.size() != kHexDigitsPerByte || !kByte) {
        return answer(replies, ReplyKind::kError, "?");
    }
    state.transmitter_filter = static_cast<std::uint8_t>(*kByte);
    return answer(replies, ReplyKind::kOk, "OK");
}
std::optional<Execution> apply_pgn_filter(std::string_view command, State& state,
                                          Replies& replies) {

    if (command == "STFPGC") {
        state.pgn_filters.clear_filters_keep_classifiers();
        state.automatic_filtering = false;
        state.automatic_filtering_requested = false;
        return answer(replies, ReplyKind::kOk, "OK");
    }
    constexpr std::string_view kPgnAddPrefix = "STFPGA";
    if (!command.starts_with(kPgnAddPrefix)) {
        return std::nullopt;
    }

    if (!j1939_protocol_selected(state)) {
        return answer(replies, ReplyKind::kError, "?");
    }
    const auto kFilter = j1939::parse_pgn_filter(command.substr(kPgnAddPrefix.size()));
    if (!kFilter) {
        return answer(replies, ReplyKind::kError, "?");
    }
    if (!state.pgn_filters.add(*kFilter)) {
        return answer(replies, ReplyKind::kError, "OUT OF MEMORY");
    }
    state.pgn_flow_classification = true;
    state.automatic_filtering = false;
    state.automatic_filtering_requested = false;
    return answer(replies, ReplyKind::kOk, "OK");
}

Execution enable_automatic(State& state, Replies& replies) {
    const bool kHadAutomatic = state.automatic_flow_filter.has_value();
    state.automatic_filtering = true;
    state.automatic_filtering_requested = true;
    state.pgn_flow_classification = true;
    state.flow_filters.clear();
    state.block_filters.clear();

    state.pass_filters_ready = !state.pass_filters.empty();
    if (state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp) {
        install_default_iso_flow_filter(state);
    } else {
        state.automatic_flow_filter.reset();
        if (kHadAutomatic) {
            state.flow_filters_ready = false;
        }
    }
    return answer(replies, ReplyKind::kOk, "OK");
}
Execution clear_bank(const FilterCommand& entry, State& state, Replies& replies) {
    (state.*(entry.bank)).clear();
    if (entry.bank == &State::pass_filters) {
        state.pass_filters_ready = true;
    }
    if (entry.bank == &State::flow_filters) {
        state.automatic_flow_filter.reset();
        state.pgn_flow_classification = false;
        state.flow_filters_ready = true;

        state.automatic_filtering = false;
        state.automatic_filtering_requested = false;
    }
    return answer(replies, ReplyKind::kOk, "OK");
}
Execution add_filter(std::string_view command, const FilterCommand& entry, State& state,
                     Replies& replies) {
    const auto kFilter = message_filter(command.substr(entry.token.size()));
    if (!kFilter) {
        return answer(replies, ReplyKind::kError, "?");
    }
    if (!(state.*(entry.bank)).add(*kFilter)) {
        return answer(replies, ReplyKind::kError, "OUT OF MEMORY");
    }
    if (entry.bank == &State::flow_filters) {

        state.flow_filters_ready = true;
        state.automatic_flow_filter.reset();

        state.pgn_flow_classification = false;
        state.automatic_filtering = false;
        state.automatic_filtering_requested = false;
    }
    return answer(replies, ReplyKind::kOk, "OK");
}

}

void clear_all_filters(State& state) {
    state.pass_filters.clear();
    state.block_filters.clear();
    state.flow_filters.clear();
    state.pgn_filters.clear();
    state.pgn_flow_classification = true;
    state.automatic_flow_filter.reset();
    state.hardware_filter = HardwareFilter{};
    state.pass_filters_ready = true;
    state.flow_filters_ready = true;
    state.automatic_filtering = false;
    state.automatic_filtering_requested = false;
}
std::optional<Execution> apply_filter(std::string_view command, State& state, Replies& replies) {
    if (command == "STFA") {
        return enable_automatic(state, replies);
    }
    if (command == "STFAC") {
        clear_all_filters(state);
        return answer(replies, ReplyKind::kOk, "OK");
    }
    constexpr std::string_view kTransmitterPrefix = "ATFT";
    if (command.starts_with(kTransmitterPrefix)) {
        return set_transmitter_filter(command.substr(kTransmitterPrefix.size()), state, replies);
    }
    if (const auto kPgn = apply_pgn_filter(command, state, replies)) {
        return kPgn;
    }
    const auto* const kClear = std::ranges::find(kClearCommands, command, &FilterCommand::token);
    if (kClear != kClearCommands.end()) {
        return clear_bank(*kClear, state, replies);
    }
    const auto* const kAdd =
        std::ranges::find_if(kAddCommands, [command](const FilterCommand& entry) noexcept {
            return command.starts_with(entry.token);
        });
    if (kAdd == kAddCommands.end()) {
        return std::nullopt;
    }
    return add_filter(command, *kAdd, state, replies);
}
}
