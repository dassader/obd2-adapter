#include "cmd_core/adaptive_timing.hpp"

#include "cmd_core/state.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
namespace obd2::cmd {
void AdaptiveTimingWindow::reset() {
    longest_interval_us_.reset();
    context_.reset();
}
std::uint64_t AdaptiveTimingWindow::begin(AdaptiveContext context) {
    if (!matches(context)) {
        reset();
        context_ = context;
    }
    if (context.mode == AdaptiveTiming::kOff || context.maximum_us == 0) {
        return context.maximum_us;
    }
    if (!longest_interval_us_) {
        return context.maximum_us;
    }
    const auto kLongest = std::min(*longest_interval_us_, context.maximum_us);

    constexpr std::uint64_t kNormalDivisor = 4;
    constexpr std::uint64_t kAggressiveDivisor = 2;
    constexpr std::uint64_t kNormalNumerator = 3;
    constexpr std::uint64_t kMinimumUs = 5000;
    const auto kDivisor =
        context.mode == AdaptiveTiming::kAggressive ? kAggressiveDivisor : kNormalDivisor;
    const auto kNumerator =
        context.mode == AdaptiveTiming::kAggressive ? std::uint64_t{1} : kNormalNumerator;
    const auto kMargin = ((kLongest / kDivisor) * kNumerator) +
                         (((kLongest % kDivisor) * kNumerator + kDivisor - 1) / kDivisor);
    const auto kBounded = kLongest + std::min(kMargin, context.maximum_us - kLongest);
    return std::min(context.maximum_us, std::max(kMinimumUs, kBounded));
}
bool AdaptiveTimingWindow::matches(const AdaptiveContext& context) const {
    return context_ && context_->mode == context.mode &&
           context_->maximum_us == context.maximum_us &&
           context_->identifier == context.identifier && context_->extended == context.extended &&
           context_->protocol == context.protocol && context_->bitrate == context.bitrate;
}
void AdaptiveTimingWindow::record(std::uint64_t longest_interval_us) {
    if (!context_ || context_->mode == AdaptiveTiming::kOff || context_->maximum_us == 0) {
        return;
    }

    longest_interval_us_ = std::min(longest_interval_us, context_->maximum_us);
}
void AdaptiveObservation::accept(std::uint64_t at_us, bool pending) {
    pending_ = pending;
    if (pending) {
        previous_.reset();
        request_completed_us_.reset();
        return;
    }
    if (previous_ && at_us < *previous_) {
        return;
    }
    const auto kPrevious = previous_ ? previous_ : request_completed_us_;
    const auto kInterval = kPrevious && at_us >= *kPrevious ? at_us - *kPrevious : 0;
    longest_ = std::max(longest_.value_or(0), kInterval);
    previous_ = at_us;
}
std::optional<std::uint64_t> AdaptiveObservation::sample() const {
    return pending_ ? std::nullopt : longest_;
}
}
