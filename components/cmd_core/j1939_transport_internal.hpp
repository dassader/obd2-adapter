#ifndef OBD2_J1939_TRANSPORT_INTERNAL_HPP
#define OBD2_J1939_TRANSPORT_INTERNAL_HPP
#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
namespace obd2::j1939::detail {

inline constexpr unsigned int kBitsPerByte = 8;
inline constexpr std::uint32_t kByteMask = 0xFF;
inline constexpr std::uint8_t kMaximumPriority = 7;

inline constexpr std::uint8_t kDefaultResponsePriority = 7;
inline constexpr std::uint8_t kReservedByte = 0xFF;
inline constexpr std::uint32_t kMillisecondsToMicroseconds = 1000;
inline constexpr unsigned int kPgnHighByteShift = 16;
inline constexpr std::size_t kDataByte3 = 2;
inline constexpr std::size_t kDataByte4 = 3;
inline constexpr std::size_t kDataByte5 = 4;
inline constexpr std::size_t kDataByte6 = 5;
inline constexpr std::size_t kDataByte7 = 6;
inline constexpr std::size_t kDataByte8 = 7;
inline constexpr std::size_t kParameter3 = 2;
inline constexpr std::size_t kParameter4 = 3;

struct TimeoutMs {
    std::uint32_t value{};
};

inline std::uint64_t add_timeout(std::uint64_t at_us, TimeoutMs timeout) {
    constexpr auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    const auto kDelta = std::uint64_t{timeout.value} * kMillisecondsToMicroseconds;
    return at_us > kMaximum - kDelta ? kMaximum : at_us + kDelta;
}

inline CanAddress can_address(const SessionAddress& address) noexcept {
    return {.source = address.source, .destination = address.destination};
}

inline std::uint16_t packet_count(std::size_t size) {
    return static_cast<std::uint16_t>((size + kTransportDataBytes - 1) / kTransportDataBytes);
}

inline std::optional<Control> control_from_byte(std::uint8_t value) noexcept {
    switch (value) {
    case static_cast<std::uint8_t>(Control::kRts):
        return Control::kRts;
    case static_cast<std::uint8_t>(Control::kCts):
        return Control::kCts;
    case static_cast<std::uint8_t>(Control::kEndOfMessageAck):
        return Control::kEndOfMessageAck;
    case static_cast<std::uint8_t>(Control::kBam):
        return Control::kBam;
    case static_cast<std::uint8_t>(Control::kAbort):
        return Control::kAbort;
    default:
        return std::nullopt;
    }
}

inline std::uint32_t control_pgn(const can::Frame& frame) {
    return (static_cast<std::uint32_t>(frame.data.at(kDataByte8)) << kPgnHighByteShift) |
           (static_cast<std::uint32_t>(frame.data.at(kDataByte7)) << kBitsPerByte) |
           static_cast<std::uint32_t>(frame.data.at(kDataByte6));
}

inline bool announcement_control(const std::optional<ControlFrame>& control) noexcept {
    return control && (control->control == Control::kBam || control->control == Control::kRts);
}

inline bool transport_frame(const can::Frame& frame, Pgn expected) noexcept {
    if (!frame.extended || frame.remote || frame.dlc != can::kMaximumDataLength) {
        return false;
    }
    const auto kId = decode_can_id(frame.id, true);
    return kId && kId->pgn == expected;
}

}
#endif
