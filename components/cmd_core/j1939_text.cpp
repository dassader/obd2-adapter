#include "cmd_core/j1939_text.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/j1939_pgn.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::j1939 {

using cmd::HexWidth;

namespace {
constexpr unsigned int kBitsPerHexDigit = 4;
constexpr std::uint32_t kHexDigitMask = 0x0F;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr unsigned int kLowByteShift = 0;
constexpr unsigned int kSecondByteShift = 8;
constexpr unsigned int kThirdByteShift = 16;
constexpr unsigned int kFourthByteShift = 24;
constexpr unsigned int kPgnIdShift = 8;
constexpr std::size_t kHexDigitCount = 16;
constexpr std::array<char, kHexDigitCount> kHexDigitChars{'0', '1', '2', '3', '4', '5', '6', '7',
                                                          '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
constexpr char kSeparator = ' ';

void append_char(HeaderText& text, char byte) {
    if (text.length < text.bytes.size()) {
        text.bytes.at(text.length) = byte;
        ++text.length;
    }
}

void append_hex(HeaderText& text, std::uint32_t value, HexWidth width) {
    const auto kDigits = static_cast<std::size_t>(width);
    for (std::size_t index = 0; index < kDigits; ++index) {
        const auto kShift = (kDigits - 1 - index) * kBitsPerHexDigit;
        const auto kDigit = static_cast<std::size_t>((value >> kShift) & kHexDigitMask);
        append_char(text, kHexDigitChars.at(kDigit));
    }
}

void append_pgn(HeaderText& text, Pgn pgn) {
    const auto kDigits = pgn_digits(pgn);
    for (const char kDigit : kDigits) {
        append_char(text, kDigit);
    }
}

void append_separator(HeaderText& text, bool spaces) {
    if (spaces) {
        append_char(text, kSeparator);
    }
}
}

std::string_view header_view(const HeaderText& text) noexcept {
    return {text.bytes.data(), text.length};
}

HeaderText header_text(const CanIdFields& id, bool formatted, bool spaces) {
    HeaderText text{};
    if (formatted) {

        append_hex(text, id.priority, HexWidth::kNibble);
        append_separator(text, spaces);

        append_pgn(text, Pgn{.value = (id.raw >> kPgnIdShift) & kPgnMask});
        append_separator(text, spaces);
        append_hex(text, id.source, HexWidth::kByte);
        return text;
    }

    append_hex(text, (id.raw >> kFourthByteShift) & kByteMask, HexWidth::kByte);
    append_separator(text, spaces);
    append_hex(text, (id.raw >> kThirdByteShift) & kByteMask, HexWidth::kByte);
    append_separator(text, spaces);
    append_hex(text, (id.raw >> kSecondByteShift) & kByteMask, HexWidth::kByte);
    append_separator(text, spaces);
    append_hex(text, (id.raw >> kLowByteShift) & kByteMask, HexWidth::kByte);
    return text;
}

FrameText assembled_prefix(const CanIdFields& id, bool formatted,
                           const Presentation& presentation) {
    FrameText text;
    if (presentation.headers) {
        const auto kHeader = header_text(id, formatted, presentation.spaces);
        text.append(header_view(kHeader));
        if (presentation.spaces) {
            text.character(' ');
        }
    }
    return text;
}

namespace {
void append_header(FrameText& text, const can::Frame& frame, const HeaderText& header,
                   const Presentation& presentation) {
    text.append(header_view(header));

    if (presentation.dlc) {
        if (presentation.spaces) {
            text.character(' ');
        }
        text.hex(frame.dlc, HexWidth::kNibble);
    }
    if (presentation.spaces && frame.dlc != 0) {
        text.character(' ');
    }
}
}

std::optional<FrameText> frame_text(const can::Frame& frame, bool formatted,
                                    const Presentation& presentation) {
    if (!can::valid_frame(frame) || frame.remote || !frame.extended) {
        return std::nullopt;
    }
    const auto kId = decode_can_id(frame.id, true);
    if (!kId) {
        return std::nullopt;
    }
    FrameText text;
    if (presentation.headers) {
        append_header(text, frame, header_text(*kId, formatted, presentation.spaces), presentation);
    }
    for (std::uint8_t index = 0; index < frame.dlc; ++index) {
        if (index != 0 && presentation.spaces) {
            text.character(' ');
        }
        text.hex(frame.data.at(index), HexWidth::kByte);
    }
    if (presentation.spaces && frame.dlc != 0) {
        text.character(kSeparator);
    }
    return text;
}

}
