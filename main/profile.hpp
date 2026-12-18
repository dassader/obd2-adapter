#ifndef OBD2_PROFILE_HPP
#define OBD2_PROFILE_HPP

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace obd2::board {
// XIAO ESP32-C6 header pins left after reserving GPIO0/2 for the
// transceivers and GPIO3/14 for the antenna. Keep USB and flash untouched.
inline constexpr std::string_view kPins = "1,16,17,18,19,20,21,22,23";
inline constexpr std::string_view kDefaults = "TWAI,21,17;TWAI,18,19";
inline constexpr std::string_view kTwai = "TWAI";
inline constexpr std::string_view kRmt = "RMT";
inline constexpr std::size_t kMaxProfile = 63;
inline constexpr std::size_t kTwaiCount = 2;
inline constexpr std::size_t kRmtCount = 2;

inline constexpr std::size_t kLedCount = 3;
using LedPins = std::array<int, kLedCount>;

struct Pins {
    int tx{};
    int rx{};
};
struct Profile {
    std::array<Pins, kTwaiCount> can{};
    std::array<Pins, kRmtCount> lin{};
    LedPins leds{};
    std::size_t led_count{};
    std::size_t can_count{};
    std::size_t lin_count{};
};
[[nodiscard]] std::optional<Profile> parse_profile(std::string_view text);
}
#endif
