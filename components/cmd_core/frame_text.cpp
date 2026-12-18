#include "cmd_core/frame_text.hpp"

#include "can_core/bus.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd {
namespace {
constexpr unsigned int kNibbleBits = 4;
constexpr unsigned int kByteBits = 8;
constexpr std::uint32_t kNibbleMask = 0xF;
constexpr std::uint32_t kHeaderBytes = 4;
constexpr std::string_view kHex = "0123456789ABCDEF";

constexpr std::array<std::uint8_t, 256> kAssembledLengthBytes{
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46,
    0x00, 0x41, 0x4C, 0x00, 0x41, 0x52, 0x00, 0x41, 0x54, 0x00, 0x42, 0x44, 0x00, 0x42, 0x49, 0x00,
    0x42, 0x52, 0x44, 0x00, 0x42, 0x52, 0x54, 0x00, 0x43, 0x41, 0x46, 0x00, 0x43, 0x45, 0x41, 0x00,
    0x43, 0x46, 0x43, 0x00, 0x43, 0x46, 0x00, 0x43, 0x4D, 0x00, 0x43, 0x50, 0x00, 0x43, 0x52, 0x41,
    0x00, 0x43, 0x53, 0x00, 0x43, 0x53, 0x4D, 0x00, 0x43, 0x56, 0x00, 0x44, 0x4D, 0x31, 0x00, 0x44,
    0x50, 0x00, 0x44, 0x50, 0x4E, 0x00, 0x44, 0x00, 0x45, 0x00, 0x46, 0x43, 0x53, 0x44, 0x00, 0x46,
    0x43, 0x53, 0x48, 0x00, 0x46, 0x43, 0x53, 0x4D, 0x00, 0x46, 0x45, 0x00, 0x46, 0x49, 0x00, 0x48,
    0x00, 0x49, 0x00, 0x49, 0x42, 0x00, 0x49, 0x46, 0x52, 0x00, 0x49, 0x47, 0x4E, 0x00, 0x49, 0x49,
    0x41, 0x00, 0x4A, 0x45, 0x00, 0x4A, 0x53, 0x00, 0x4A, 0x48, 0x46, 0x00, 0x4A, 0x54, 0x4D, 0x00,
    0x4B, 0x57, 0x00, 0x4C, 0x50, 0x00, 0x4C, 0x00, 0x4D, 0x41, 0x00, 0x4D, 0x50, 0x00, 0x4D, 0x52,
    0x00, 0x4D, 0x54, 0x00, 0x4D, 0x00, 0x4E, 0x4C, 0x00, 0x50, 0x42, 0x00, 0x50, 0x43, 0x00, 0x50,
    0x50, 0x53, 0x00, 0x50, 0x50, 0x00, 0x52, 0x41, 0x00, 0x52, 0x44, 0x00, 0x52, 0x54, 0x52, 0x00,
    0x52, 0x56, 0x00, 0x52, 0x00, 0x53, 0x44, 0x00, 0x53, 0x48, 0x00, 0x53, 0x49, 0x00, 0x53, 0x50,
    0x00, 0x53, 0x52, 0x00, 0x53, 0x53, 0x00, 0x53, 0x54, 0x00, 0x53, 0x57, 0x00, 0x53, 0x00, 0x54,
    0x41, 0x00, 0x54, 0x50, 0x00, 0x56, 0x00, 0x57, 0x4D, 0x00, 0x57, 0x53, 0x00, 0x5A, 0x00, 0x40,
    0x31, 0x00, 0x40, 0x32, 0x00, 0x40, 0x33, 0x00, 0xA1, 0xDF, 0x02, 0x00, 0x0E, 0x82, 0xA4, 0xDF,
};
void separator(FrameText& text, const Presentation& presentation) {
    if (presentation.spaces) {
        text.character(' ');
    }
}
void extended_header(const can::Frame& frame, const Presentation& presentation, FrameText& text) {
    for (std::uint32_t index = 0; index < kHeaderBytes; ++index) {
        if (index != 0) {
            separator(text, presentation);
        }
        const auto kShift = kByteBits * (kHeaderBytes - index - 1);
        text.hex(frame.id >> kShift, HexWidth::kByte);
    }
}
void header_text(const can::Frame& frame, const Presentation& presentation, FrameText& text) {
    if (!presentation.headers) {
        return;
    }
    if (frame.extended) {
        extended_header(frame, presentation, text);
    } else {
        text.hex(frame.id, HexWidth::kCan11);
    }
    separator(text, presentation);
    if (presentation.dlc) {
        text.character(kHex.at(frame.dlc));
        separator(text, presentation);
    }
}
void data_text(FrameText& text, std::span<const std::uint8_t> data,
               const Presentation& presentation) {
    for (std::size_t index = 0; index < data.size(); ++index) {
        if (index != 0) {
            separator(text, presentation);
        }
        text.hex(data[index], HexWidth::kByte);
    }
    if (!data.empty()) {
        separator(text, presentation);
    }
}

}
void FrameText::hex(std::uint32_t value, HexWidth width) {
    for (auto digits = static_cast<unsigned int>(width); digits != 0; --digits) {
        character(kHex.at((value >> ((digits - 1) * kNibbleBits)) & kNibbleMask));
    }
}
std::optional<FrameText> frame_text(const can::Frame& frame, const Presentation& presentation) {
    return frame_text(frame, presentation, frame.dlc);
}
std::optional<FrameText> frame_text(const can::Frame& frame, const Presentation& presentation,
                                    std::size_t data_size) {
    if (!can::valid_frame(frame) || data_size > frame.dlc ||
        (frame.remote && data_size != frame.dlc)) {
        return std::nullopt;
    }
    FrameText text;
    header_text(frame, presentation, text);
    if (frame.remote) {
        text.append("RTR");
    } else {
        data_text(text, std::span{frame.data}.first(data_size), presentation);
    }
    return text;
}
std::optional<FrameText> assembled_prefix(const can::Frame& frame, const Presentation& presentation,
                                          std::size_t payload_size,
                                          std::optional<std::uint8_t> address) {
    if (!can::valid_frame(frame)) {
        return std::nullopt;
    }

    auto message_presentation = presentation;
    message_presentation.dlc = false;
    auto prefix = frame_text({.id = frame.id, .extended = frame.extended}, message_presentation);
    if (prefix && presentation.headers && presentation.dlc) {
        constexpr std::size_t kByteMask = 0xFF;
        const auto kIndex = (payload_size + (address ? 1U : 0U)) & kByteMask;
        prefix->character(std::bit_cast<char>(kAssembledLengthBytes.at(kIndex)));
        separator(*prefix, presentation);
    }

    if (prefix && presentation.headers && address) {
        prefix->hex(*address, HexWidth::kByte);
        separator(*prefix, presentation);
    }
    return prefix;
}
}
