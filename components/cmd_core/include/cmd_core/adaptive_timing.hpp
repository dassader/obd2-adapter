#ifndef OBD2_CMD_CORE_ADAPTIVE_TIMING_HPP
#define OBD2_CMD_CORE_ADAPTIVE_TIMING_HPP
#include "cmd_core/state.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
struct AdaptiveContext {
    AdaptiveTiming mode{AdaptiveTiming::kOff};
    std::uint64_t maximum_us{};
    std::uint32_t identifier{};
    bool extended{false};
    std::uint8_t protocol{};
    std::uint32_t bitrate{};
};

class AdaptiveTimingWindow final {
  public:
    [[nodiscard]] std::uint64_t begin(AdaptiveContext context);
    void record(std::uint64_t longest_interval_us);
    void reset();

  private:
    [[nodiscard]] bool matches(const AdaptiveContext& context) const;
    std::optional<std::uint64_t> longest_interval_us_;
    std::optional<AdaptiveContext> context_;
};

class AdaptiveObservation final {
  public:
    AdaptiveObservation() = default;
    explicit AdaptiveObservation(std::uint64_t request_completed_us)
        : request_completed_us_(request_completed_us) {}
    void accept(std::uint64_t at_us, bool pending);
    [[nodiscard]] std::optional<std::uint64_t> sample() const;

  private:
    std::optional<std::uint64_t> request_completed_us_;
    std::optional<std::uint64_t> previous_;
    std::optional<std::uint64_t> longest_;
    bool pending_{false};
};
}
#endif
