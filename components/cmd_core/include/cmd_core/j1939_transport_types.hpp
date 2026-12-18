#ifndef OBD2_J1939_TYPES_HPP
#define OBD2_J1939_TYPES_HPP
#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>

namespace obd2::j1939 {

inline constexpr Pgn kTransportControlPgn{0x00EC00};
inline constexpr Pgn kTransportDataPgn{0x00EB00};
inline constexpr std::size_t kTransportDataBytes = 7;
inline constexpr std::size_t kControlParameterCount = 4;
inline constexpr std::uint8_t kMaximumPackets = 255;
inline constexpr std::uint32_t kDefaultBamIntervalMs = 50;
inline constexpr std::uint32_t kMaximumBamIntervalMs = 200;
inline constexpr std::uint32_t kDefaultTrTimeoutMs = 200;
inline constexpr std::uint8_t kMaximumCtsRetries = 2;
inline constexpr std::uint32_t kDefaultCtsAckTimeoutMs = 1250;
inline constexpr std::uint32_t kDefaultCtsZeroTimeoutMs = 1050;
inline constexpr std::uint32_t kDefaultBamReceiveTimeoutMs = 250;
inline constexpr std::uint32_t kDefaultDirectedDataTimeoutMs = 750;
inline constexpr std::uint32_t kDefaultCtsResponseTimeoutMs = 1250;
inline constexpr std::size_t kMaximumTransportPayload = kTransportDataBytes * kMaximumPackets;
inline constexpr std::size_t kMinimumTransportPayload = 9;

inline constexpr std::uint8_t kAbortBusy = 1;
inline constexpr std::uint8_t kAbortResource = 2;
inline constexpr std::uint8_t kAbortTimeout = 3;
inline constexpr std::uint8_t kAbortCtsDuringTransfer = 4;
inline constexpr std::uint8_t kAbortUnassigned = 255;

enum class Control : std::uint8_t {
    kRts = 0x10,
    kCts = 0x11,
    kEndOfMessageAck = 0x13,
    kBam = 0x20,
    kAbort = 0xFF
};

struct SessionAddress {
    std::uint8_t priority{};
    std::uint8_t source{};
    std::uint8_t destination{kBroadcastAddress};
};

struct ControlFrame {
    Control control{};
    Pgn pgn{};
    std::array<std::uint8_t, kControlParameterCount> parameters{};
    std::uint8_t priority{};
    std::uint8_t source{};
    std::uint8_t destination{};
};

[[nodiscard]] bool valid_announcement(const ControlFrame& frame) noexcept;

struct ObservedCtsWindow {
    std::uint8_t maximum_packets{kMaximumPackets};
    std::uint8_t retry_start{1};
    std::optional<std::uint8_t> remaining;
};

[[nodiscard]] std::optional<std::uint16_t> observe_cts_window(const ControlFrame& control,
                                                              std::uint16_t total,
                                                              std::uint16_t received,
                                                              ObservedCtsWindow& window);

struct DataFrame {
    std::uint8_t sequence{};
    std::array<std::uint8_t, kTransportDataBytes> data{};
    std::uint8_t priority{};
    std::uint8_t source{};
    std::uint8_t destination{};
};

[[nodiscard]] std::optional<ControlFrame> decode_control(const can::Frame& frame);
[[nodiscard]] std::optional<DataFrame> decode_data(const can::Frame& frame);
[[nodiscard]] std::optional<can::Frame>
encode_control(Control control, const SessionAddress& address, Pgn pgn,
               const std::array<std::uint8_t, kControlParameterCount>& parameters);
[[nodiscard]] std::optional<can::Frame> encode_data(std::uint8_t sequence,
                                                    std::span<const std::uint8_t> data,
                                                    const SessionAddress& address);

struct ReceiveTiming {

    std::uint32_t bam_timeout_ms{kDefaultBamReceiveTimeoutMs};
    std::uint32_t directed_data_timeout_ms{kDefaultDirectedDataTimeoutMs};
    std::uint32_t cts_response_timeout_ms{kDefaultCtsResponseTimeoutMs};

    std::uint32_t tr_timeout_ms{kDefaultTrTimeoutMs};

    std::uint32_t cts_zero_timeout_ms{kDefaultCtsZeroTimeoutMs};
};

}
#endif
