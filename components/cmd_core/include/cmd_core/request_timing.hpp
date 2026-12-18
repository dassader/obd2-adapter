#ifndef OBD2_CMD_CORE_REQUEST_TIMING_HPP
#define OBD2_CMD_CORE_REQUEST_TIMING_HPP
#include "cmd_core/adaptive_timing.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {

class RequestTiming final {
  public:
    void response_received(std::uint64_t at_us) {
        last_response_us_ = at_us;
    }
    [[nodiscard]] std::optional<std::uint64_t>
    next_request_deadline(std::uint64_t interval_us) const;
    void consume() {
        last_response_us_.reset();
    }
    [[nodiscard]] AdaptiveTimingWindow& adaptive() {
        return adaptive_;
    }

  private:
    std::optional<std::uint64_t> last_response_us_;
    AdaptiveTimingWindow adaptive_;
};
}
#endif
