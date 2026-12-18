#include "lin_core/bus.hpp"
#include "lin_runtime/runtime.hpp"
#include "schedule.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
#include <optional>
#include <span>
#include <utility>

namespace obd2::lin {
namespace {
PollResult consume(Results& state) {
    auto result = state.entries.at(state.head);
    state.head = (state.head + 1U) % kDepth;
    --state.count;
    state.promised = false;
    return result;
}
}
void record_poll(Results& state, const PollResult& result) {
    const std::scoped_lock kLock{state.lock};
    state.entries.at((state.head + state.count) % kDepth) = result;
    if (state.count == kDepth) {
        ++state.lost;
        state.overflow = true;
        state.head = (state.head + 1U) % kDepth;
    } else {
        ++state.count;
    }
}
std::optional<PollResult> Runtime::pop_poll() {
    auto& state = scheduler_->results;
    const std::scoped_lock kLock{state.lock};
    if (state.overflow && !state.promised) {
        state.overflow = false;
        state.promised = true;
        return PollResult{.status = Result::kOverflow};
    }
    if (state.count == 0) {
        return std::nullopt;
    }
    return consume(state);
}
void Runtime::drain_polls(PollBatch& batch, std::size_t limit) {
    auto& state = scheduler_->results;
    const std::scoped_lock kLock{state.lock};
    batch.lost = std::exchange(state.lost, 0);
    state.overflow = false;
    batch.size = std::min({state.count, limit, batch.items.size()});
    for (auto& item : std::span{batch.items}.first(batch.size)) {
        item = consume(state);
    }
}
void clear_poll_results(Results& state) {
    const std::scoped_lock kLock{state.lock};
    state.head = 0;
    state.count = 0;
    state.overflow = false;
    state.promised = false;
    state.lost = 0;
}
}
