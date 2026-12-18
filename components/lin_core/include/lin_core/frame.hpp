#ifndef OBD2_LIN_CORE_FRAME_HPP
#define OBD2_LIN_CORE_FRAME_HPP
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::lin {
inline constexpr std::size_t kPayload = 8;
inline constexpr std::uint8_t kRequest = 0x3C;
inline constexpr std::uint8_t kResponse = 0x3D;
inline constexpr std::uint8_t kSync = 0x55;
inline constexpr unsigned kDefaultBaud = 19200;
inline constexpr unsigned kMicros = 1000000;
inline constexpr unsigned kCharacterBits = 10;
enum class Role : std::uint8_t { kClosed, kMaster, kSlave };
struct Frame {
    std::array<std::uint8_t, kPayload + 1> bytes{};
    std::uint8_t id{};
    std::uint8_t length{};
    bool classic{};
    bool publish{};
};
[[nodiscard]] inline std::span<const std::uint8_t> payload_bytes(const Frame& frame) {
    return std::span{frame.bytes}.first(frame.length);
}
[[nodiscard]] inline std::span<const std::uint8_t> wire_bytes(const Frame& frame) {
    return std::span{frame.bytes}.first(frame.length + 1U);
}
[[nodiscard]] std::uint8_t checksum(const Frame& frame);

[[nodiscard]] std::uint8_t pid(std::uint8_t id);
}
#endif
