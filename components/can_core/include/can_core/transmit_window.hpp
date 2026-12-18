#ifndef OBD2_CAN_CORE_TRANSMIT_WINDOW_HPP
#define OBD2_CAN_CORE_TRANSMIT_WINDOW_HPP

#include "can_core/bus.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

namespace obd2::can {

class TransmitWindow {
  public:
    struct Start {
        std::uint64_t at_us{};
        std::uint32_t access_ms{};
        std::optional<std::uint64_t> stop_at_us{std::nullopt};
    };
    explicit TransmitWindow(Start start)
        : started_us_(start.at_us),
          access_until_us_(
              after({.at_us = start.at_us, .duration_us = start.access_ms * kUsPerMs})),
          stop_at_us_(start.stop_at_us) {}
    void observe_access(std::uint64_t at_us) {
        if (at_us >= started_us_ && at_us < access_until_us_ &&
            (!accessed_us_ || at_us < *accessed_us_)) {
            accessed_us_ = at_us;
        }
    }
    [[nodiscard]] bool accessed() const {
        return accessed_us_.has_value();
    }
    [[nodiscard]] std::uint64_t remaining_us(std::uint64_t now_us) const {
        const auto kUntil = std::min(access_until_us_, stop_at_us_.value_or(access_until_us_));
        return now_us < kUntil ? kUntil - now_us : 0;
    }
    [[nodiscard]] BusResult expired_result() const {

        return access_until_us_ == started_us_ || accessed() ? BusResult::kConfirmationTimeout
                                                             : BusResult::kTimeout;
    }
    [[nodiscard]] BusResult completed(bool success, std::uint64_t at_us) {
        if (!success) {
            return BusResult::kFailure;
        }
        observe_access(at_us);
        return remaining_us(at_us) != 0 && accessed() ? BusResult::kOk : expired_result();
    }

  private:
    static constexpr std::uint64_t kUsPerMs = 1000;
    struct Interval {
        std::uint64_t at_us{};
        std::uint64_t duration_us{};
    };
    static std::uint64_t after(Interval interval) {
        return interval.at_us +
               std::min(interval.duration_us,
                        std::numeric_limits<std::uint64_t>::max() - interval.at_us);
    }
    std::uint64_t started_us_{};
    std::uint64_t access_until_us_{};
    std::optional<std::uint64_t> stop_at_us_;
    std::optional<std::uint64_t> accessed_us_;
};
}
#endif
