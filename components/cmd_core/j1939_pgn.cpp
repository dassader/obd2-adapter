#include "cmd_core/j1939_pgn.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::j1939 {
namespace {
constexpr unsigned int kBitsPerHexDigit = 4;
constexpr std::uint32_t kHexDigitMask = 0x0F;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint32_t kLowSixteenBitsMask = 0xFFFF;
constexpr unsigned int kExtraByteShift = 16;
constexpr unsigned int kPduFormatShift = 8;
constexpr unsigned int kPgnShift = 8;
constexpr unsigned int kPriorityShift = 26;
constexpr std::uint32_t kPriorityMask = 0x07;
constexpr std::uint32_t kExtendedIdMask = 0x1FFFFFFF;
constexpr std::uint32_t kDataPageExtraByteMask = 0x01;
constexpr std::size_t kHexDigitCount = 16;
constexpr std::array<char, kHexDigitCount> kHexDigitChars{'0', '1', '2', '3', '4', '5', '6', '7',
                                                          '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};

[[nodiscard]] std::optional<std::uint8_t> hex_value(char byte) noexcept {
    constexpr std::uint8_t kLettersOffset = 10;
    if (byte >= '0' && byte <= '9') {
        return static_cast<std::uint8_t>(byte - '0');
    }
    if (byte >= 'A' && byte <= 'F') {
        return static_cast<std::uint8_t>(byte - 'A' + kLettersOffset);
    }
    if (byte >= 'a' && byte <= 'f') {
        return static_cast<std::uint8_t>(byte - 'a' + kLettersOffset);
    }
    return std::nullopt;
}
}

std::optional<Pgn> parse_pgn(std::string_view text) noexcept {
    if (text.size() < kMinimumPgnHexDigits || text.size() > kMaximumPgnHexDigits) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    for (const char kByte : text) {
        const auto kDigit = hex_value(kByte);
        if (!kDigit) {
            return std::nullopt;
        }
        value = (value << kBitsPerHexDigit) | static_cast<std::uint32_t>(*kDigit);
    }

    const auto kDataPage = ((value >> kExtraByteShift) & kDataPageExtraByteMask) << kExtraByteShift;
    return Pgn{.value = kDataPage | (value & kLowSixteenBitsMask)};
}

std::optional<std::uint8_t> parse_hex_byte(std::string_view text) {
    if (text.size() != kByteHexDigits) {
        return std::nullopt;
    }
    const auto kHigh = hex_value(text.at(0));
    const auto kLow = hex_value(text.at(1));
    if (!kHigh || !kLow) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>((*kHigh << kBitsPerHexDigit) | *kLow);
}

bool is_pdu1(Pgn pgn) noexcept {
    const auto kFormat =
        static_cast<std::uint8_t>(((pgn.value & kPgnMask) >> kPduFormatShift) & kByteMask);
    return kFormat <= kPdu1MaximumFormat;
}

Pgn canonical_pgn(std::uint32_t value) noexcept {
    auto pgn = value & kPgnMask;
    if (is_pdu1(Pgn{.value = pgn})) {
        pgn &= kPdu1PgnMask;
    }
    return Pgn{.value = pgn};
}

std::optional<std::uint32_t> encode_can_id(std::uint8_t priority, Pgn pgn,
                                           CanAddress address) noexcept {
    if (priority > kPriorityMask) {
        return std::nullopt;
    }
    const auto kCanonical = canonical_pgn(pgn.value);
    const bool kPdu1 = is_pdu1(kCanonical);
    if (!kPdu1 && address.destination != kBroadcastAddress) {
        return std::nullopt;
    }
    const auto kSpecific = kPdu1 ? address.destination : (kCanonical.value & kByteMask);
    const auto kId = (static_cast<std::uint32_t>(priority) << kPriorityShift) |
                     ((kCanonical.value & kPdu1PgnMask) << kPduFormatShift) |
                     (kSpecific << kPduFormatShift) | static_cast<std::uint32_t>(address.source);
    return kId;
}

std::optional<CanIdFields> decode_can_id(std::uint32_t id, bool extended) noexcept {
    if (!extended || id > kExtendedIdMask) {
        return std::nullopt;
    }
    std::uint32_t pgn = (id >> kPgnShift) & kPgnMask;
    const auto kFormat = static_cast<std::uint8_t>((pgn >> kPduFormatShift) & kByteMask);
    const auto kSpecific = static_cast<std::uint8_t>(pgn & kByteMask);
    const bool kPdu1 = kFormat <= kPdu1MaximumFormat;
    std::uint8_t destination = kBroadcastAddress;
    if (kPdu1) {
        destination = kSpecific;
        pgn &= kPdu1PgnMask;
    }
    return CanIdFields{.priority =
                           static_cast<std::uint8_t>((id >> kPriorityShift) & kPriorityMask),
                       .pgn = Pgn{.value = pgn},
                       .source = static_cast<std::uint8_t>(id & kByteMask),
                       .destination = destination,
                       .pdu1 = kPdu1,
                       .raw = id};
}

std::array<char, kPgnTextLength> pgn_digits(Pgn pgn) {
    std::array<char, kPgnTextLength> digits{};
    const auto kValue = pgn.value & kPgnMask;
    for (std::size_t index = 0; index < digits.size(); ++index) {
        const auto kShift = (digits.size() - 1 - index) * kBitsPerHexDigit;
        const auto kDigit = static_cast<std::size_t>((kValue >> kShift) & kHexDigitMask);
        digits.at(index) = kHexDigitChars.at(kDigit);
    }
    return digits;
}

std::string_view pgn_text(std::array<char, kPgnTextLength>& storage, Pgn pgn) {
    storage = pgn_digits(pgn);
    return {storage.data(), storage.size()};
}
}
