#include "cmd_core/j1939_tp_text.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_text.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace obd2::j1939 {
namespace {
constexpr unsigned int kBitsPerByte = 8;
constexpr cmd::HexWidth kTpLengthWidth = cmd::HexWidth::kCan11;
constexpr char kSeparator = ' ';
constexpr char kSequenceSeparator = ':';

std::optional<std::uint16_t> total_message_size(const ControlFrame& control) {
    if (control.control != Control::kBam && control.control != Control::kRts) {
        return std::nullopt;
    }
    const auto kSize = static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(control.parameters.at(0)) |
        (static_cast<std::uint16_t>(control.parameters.at(1)) << kBitsPerByte));
    if (kSize < kMinimumTransportPayload || kSize > kMaximumTransportPayload) {
        return std::nullopt;
    }
    return kSize;
}

FrameText length_text(std::uint16_t size, bool spaces) {
    FrameText text;

    text.hex(size, kTpLengthWidth);
    if (spaces) {
        text.character(kSeparator);
    }
    return text;
}

std::optional<FrameText> data_text(const can::Frame& frame, bool formatted,
                                   const Presentation& presentation) {
    const auto kData = decode_data(frame);
    if (!kData) {
        return std::nullopt;
    }
    if (presentation.headers) {

        return frame_text(frame, formatted, presentation);
    }
    FrameText text;
    text.hex(kData->sequence, cmd::HexWidth::kByte);
    text.character(kSequenceSeparator);
    if (presentation.spaces) {
        text.character(kSeparator);
    }
    for (std::size_t index = 0; index < kData->data.size(); ++index) {
        if (index != 0 && presentation.spaces) {
            text.character(kSeparator);
        }
        text.hex(kData->data.at(index), cmd::HexWidth::kByte);
    }
    if (presentation.spaces) {
        text.character(kSeparator);
    }
    return text;
}
}

bool is_tp_frame(const can::Frame& frame) noexcept {
    const auto kId = decode_can_id(frame.id, frame.extended);
    return kId && (kId->pgn == kTransportControlPgn || kId->pgn == kTransportDataPgn);
}

std::optional<FrameText> tp_text(const can::Frame& frame, TpTextKind kind, bool formatted,
                                 const Presentation& presentation) {
    if (kind == TpTextKind::kRaw) {

        return frame_text(frame, formatted, presentation);
    }
    if (kind == TpTextKind::kLength) {
        const auto kControl = decode_control(frame);
        if (!kControl) {
            return std::nullopt;
        }
        const auto kSize = total_message_size(*kControl);
        if (!kSize) {
            return std::nullopt;
        }
        if (presentation.headers) {

            return frame_text(frame, formatted, presentation);
        }
        return length_text(*kSize, presentation.spaces);
    }
    if (kind == TpTextKind::kData) {
        return data_text(frame, formatted, presentation);
    }
    return std::nullopt;
}

}
