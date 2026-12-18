#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
namespace obd2::j1939 {
std::optional<ControlFrame> decode_control(const can::Frame& frame) {
    const auto kId = decode_can_id(frame.id, frame.extended);
    if (!detail::transport_frame(frame, kTransportControlPgn) || !kId) {
        return std::nullopt;
    }
    const auto kControl = detail::control_from_byte(frame.data.at(0));
    if (!kControl) {
        return std::nullopt;
    }
    return ControlFrame{.control = *kControl,
                        .pgn = canonical_pgn(detail::control_pgn(frame)),
                        .parameters = {frame.data.at(1), frame.data.at(detail::kDataByte3),
                                       frame.data.at(detail::kDataByte4),
                                       frame.data.at(detail::kDataByte5)},
                        .priority = kId->priority,
                        .source = kId->source,
                        .destination = kId->destination};
}

bool valid_announcement(const ControlFrame& frame) noexcept {
    const bool kBam = frame.control == Control::kBam;
    if (!kBam && frame.control != Control::kRts) {
        return false;
    }
    const auto kSize = static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(std::get<0>(frame.parameters)) |
        (static_cast<std::uint16_t>(std::get<1>(frame.parameters)) << detail::kBitsPerByte));
    if (kSize < kMinimumTransportPayload || kSize > kMaximumTransportPayload ||
        std::get<detail::kParameter3>(frame.parameters) != detail::packet_count(kSize)) {
        return false;
    }

    return kBam ? frame.destination == kBroadcastAddress
                : frame.destination != kBroadcastAddress &&
                      std::get<detail::kParameter4>(frame.parameters) != 0;
}

std::optional<DataFrame> decode_data(const can::Frame& frame) {
    const auto kId = decode_can_id(frame.id, frame.extended);
    if (!detail::transport_frame(frame, kTransportDataPgn) || !kId || frame.data.at(0) == 0) {
        return std::nullopt;
    }
    return DataFrame{.sequence = frame.data.at(0),
                     .data = {frame.data.at(1), frame.data.at(detail::kDataByte3),
                              frame.data.at(detail::kDataByte4), frame.data.at(detail::kDataByte5),
                              frame.data.at(detail::kDataByte6), frame.data.at(detail::kDataByte7),
                              frame.data.at(detail::kDataByte8)},
                     .priority = kId->priority,
                     .source = kId->source,
                     .destination = kId->destination};
}

std::optional<can::Frame>
encode_control(Control control, const SessionAddress& address, Pgn pgn,
               const std::array<std::uint8_t, kControlParameterCount>& parameters) {
    if (address.priority > detail::kMaximumPriority) {
        return std::nullopt;
    }
    const auto kPgn = canonical_pgn(pgn.value);

    const auto kId =
        encode_can_id(address.priority, kTransportControlPgn, detail::can_address(address));
    if (!kId) {
        return std::nullopt;
    }
    can::Frame frame{.id = *kId, .extended = true};
    frame.dlc = static_cast<std::uint8_t>(can::kMaximumDataLength);
    frame.data.at(0) = static_cast<std::uint8_t>(control);
    for (std::size_t index = 0; index < kControlParameterCount; ++index) {
        frame.data.at(index + 1) = parameters.at(index);
    }
    frame.data.at(detail::kDataByte6) = static_cast<std::uint8_t>(kPgn.value & detail::kByteMask);
    frame.data.at(detail::kDataByte7) =
        static_cast<std::uint8_t>((kPgn.value >> detail::kBitsPerByte) & detail::kByteMask);
    frame.data.at(detail::kDataByte8) =
        static_cast<std::uint8_t>((kPgn.value >> detail::kPgnHighByteShift) & detail::kByteMask);
    return frame;
}

std::optional<can::Frame> encode_data(std::uint8_t sequence, std::span<const std::uint8_t> data,
                                      const SessionAddress& address) {
    if (sequence == 0 || data.empty() || data.size() > kTransportDataBytes ||
        address.priority > detail::kMaximumPriority) {
        return std::nullopt;
    }
    const auto kId =
        encode_can_id(address.priority, kTransportDataPgn, detail::can_address(address));
    if (!kId) {
        return std::nullopt;
    }
    can::Frame frame{.id = *kId, .extended = true};
    frame.dlc = static_cast<std::uint8_t>(can::kMaximumDataLength);
    frame.data.fill(detail::kReservedByte);
    frame.data.at(0) = sequence;
    for (std::size_t index = 0; index < data.size(); ++index) {
        frame.data.at(index + 1) = data[index];
    }
    return frame;
}

std::optional<std::uint16_t> observe_cts_window(const ControlFrame& control, std::uint16_t total,
                                                std::uint16_t received, ObservedCtsWindow& window) {
    if (control.control != Control::kCts) {
        return std::nullopt;
    }
    const auto kPackets = control.parameters.at(0);
    if (kPackets == 0) {
        window.remaining = 0;
        return received;
    }
    const auto kNext = control.parameters.at(1);
    if (kNext < window.retry_start || kNext > total || kNext > received + 1 ||
        kPackets > window.maximum_packets || kPackets > total - (kNext - 1)) {
        return std::nullopt;
    }
    window.remaining = kPackets;
    window.retry_start = kNext;
    return static_cast<std::uint16_t>(kNext - 1);
}
}
