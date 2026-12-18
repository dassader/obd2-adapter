#include "cmd_core/request_timing.hpp"

#include <cstdint>
#include <limits>
#include <optional>
namespace obd2::cmd {
std::optional<std::uint64_t> RequestTiming::next_request_deadline(std::uint64_t interval_us) const {
    if (!last_response_us_) {
        return std::nullopt;
    }

    constexpr auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    const auto kRemaining = kMaximum - *last_response_us_;
    return *last_response_us_ + (interval_us > kRemaining ? kRemaining : interval_us);
}
}
