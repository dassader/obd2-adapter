#ifndef OBD2_CAN_CORE_TIMING_HPP
#define OBD2_CAN_CORE_TIMING_HPP

#include "can_core/limits.h"

#include <cstdint>
#include <optional>

namespace obd2::can {

inline constexpr std::uint32_t kMinimumBrp =
    static_cast<std::uint32_t>(C6TimingLimit::kObd2C6BrpMin);
inline constexpr std::uint32_t kBrpStep = static_cast<std::uint32_t>(C6TimingLimit::kObd2C6BrpStep);
inline constexpr std::uint32_t kMaximumBrp =
    static_cast<std::uint32_t>(C6TimingLimit::kObd2C6BrpMax);
inline constexpr std::uint8_t kMaximumSegment1 =
    static_cast<std::uint8_t>(C6TimingLimit::kObd2C6Tseg1Max);
inline constexpr std::uint8_t kMaximumSegment2 =
    static_cast<std::uint8_t>(C6TimingLimit::kObd2C6Tseg2Max);
inline constexpr std::uint8_t kMaximumSjw = static_cast<std::uint8_t>(C6TimingLimit::kObd2C6SjwMax);

struct Timing {
    std::uint32_t clock_hz{};
    std::uint32_t brp{};
    std::uint8_t segment1{};
    std::uint8_t segment2{};
    std::uint8_t sjw{};
};

[[nodiscard]] std::optional<Timing> nearest_timing(std::uint32_t clock_hz,
                                                   std::uint32_t requested_bps);
[[nodiscard]] std::uint32_t rounded_bitrate(const Timing& timing);
[[nodiscard]] bool valid_timing(const Timing& timing);

}
#endif
