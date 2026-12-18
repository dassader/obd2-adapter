#include "lin_core/frame.hpp"

#include <bit>
#include <cstdint>
#include <limits>

namespace obd2::lin {
namespace {
constexpr auto kByteMax = std::numeric_limits<std::uint8_t>::max();
}
std::uint8_t pid(std::uint8_t id) {
    constexpr unsigned kP0Mask = 0x17;
    constexpr unsigned kP1Mask = 0x3A;
    constexpr unsigned kP0 = 0x40;
    constexpr unsigned kP1 = 0x80;
    return static_cast<std::uint8_t>(id | (((std::popcount(id & kP0Mask) & 1) != 0) ? kP0 : 0U) |
                                     (((std::popcount(id & kP1Mask) & 1) == 0) ? kP1 : 0U));
}
std::uint8_t checksum(const Frame& frame) {
    unsigned sum = frame.classic ? 0U : pid(frame.id);
    for (auto byte : payload_bytes(frame)) {
        sum += byte;
        if (sum > kByteMax) {
            sum -= kByteMax;
        }
    }
    return static_cast<std::uint8_t>(kByteMax - sum);
}
}
