#ifndef OBD2_WS_REPLY_HPP
#define OBD2_WS_REPLY_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace obd2::link::detail {
// Send a single unmasked server frame through the same bounded partial-write
// loop as TCP. A binary frame preserves non-ASCII bytes across chunk boundaries.
inline constexpr std::size_t kReplyCapacity = 512;
inline constexpr std::size_t kBaseHeader = 2;
inline constexpr std::size_t kExtendedHeader = 4;
using ReplyFrame = std::array<char, kReplyCapacity + kExtendedHeader>;
inline std::string_view encode_reply(std::string_view bytes, ReplyFrame& frame) {
    if (bytes.size() > kReplyCapacity) {
        return {};
    }
    constexpr unsigned kTextOpcode = 0x81;
    constexpr unsigned kBinaryOpcode = 0x82;
    constexpr unsigned kAsciiLimit = 128;
    constexpr std::size_t kShortLimit = 125;
    constexpr unsigned kByteBits = 8;
    constexpr unsigned kByteMask = 255;
    const bool kText =
        std::ranges::all_of(bytes, [](unsigned char byte) { return byte < kAsciiLimit; });
    frame[0] = static_cast<char>(kText ? kTextOpcode : kBinaryOpcode);
    const bool kShort = bytes.size() <= kShortLimit;
    frame[1] = static_cast<char>(kShort ? bytes.size() : kShortLimit + 1);
    if (!kShort) {
        frame[kBaseHeader] = static_cast<char>(bytes.size() >> kByteBits);
        frame[kBaseHeader + 1] = static_cast<char>(bytes.size() & kByteMask);
    }
    const std::size_t kHeader = kShort ? kBaseHeader : kExtendedHeader;
    std::ranges::copy(bytes, std::span{frame}.subspan(kHeader).begin());
    return {frame.data(), bytes.size() + kHeader};
}
}
#endif
