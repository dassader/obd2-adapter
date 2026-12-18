#include "initialization_commands.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}

bool mark(State& state, InitializationState source) noexcept {
    if (!state.protocol) {
        clear_initialization(state);
        return false;
    }
    state.initialization = source;
    state.initialization_protocol = state.protocol;
    return true;
}
}

bool protocol_active(const State& state) noexcept {
    if (state.initialization == InitializationState::kInactive || !state.initialization_protocol ||
        !state.protocol) {
        return false;
    }
    const auto& active = *state.initialization_protocol;
    const auto& current = *state.protocol;
    if (active.preset.id != current.preset.id ||
        active.preset.transport != current.preset.transport ||
        active.preset.extended != current.preset.extended ||
        active.options.listen_only != current.options.listen_only) {
        return false;
    }
    const auto& left = active.options.timing;
    const auto& right = current.options.timing;
    return left.clock_hz == right.clock_hz && left.brp == right.brp &&
           left.segment1 == right.segment1 && left.segment2 == right.segment2 &&
           left.sjw == right.sjw;
}

bool mark_initialized(State& state) noexcept {
    return mark(state, InitializationState::kInitialized);
}

bool bypass_initialization(State& state) noexcept {
    return mark(state, InitializationState::kBypassed);
}

void clear_initialization(State& state) noexcept {
    state.initialization = InitializationState::kInactive;
    state.initialization_protocol.reset();
}

std::optional<Execution> apply_initialization_command(std::string_view command, State& state,
                                                      Replies& replies) {
    if (command != "ATIA") {
        return std::nullopt;
    }

    return answer(replies, ReplyKind::kData, protocol_active(state) ? "Y" : "N");
}
}
