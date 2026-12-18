#ifndef OBD2_CMD_CORE_NUMBERS_HPP
#define OBD2_CMD_CORE_NUMBERS_HPP

#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace obd2::cmd {
inline std::optional<std::uint8_t> hex_digit(char byte) {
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

inline std::optional<std::uint32_t> hex_number(std::string_view text) {
    constexpr unsigned int kBitsPerDigit = 4;
    constexpr auto kMaximumDigits = std::numeric_limits<std::uint32_t>::digits / kBitsPerDigit;
    if (text.empty() || text.size() > kMaximumDigits) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    for (const char kByte : text) {
        const auto kDigit = hex_digit(kByte);
        if (!kDigit) {
            return std::nullopt;
        }
        value = (value << kBitsPerDigit) | *kDigit;
    }
    return value;
}

inline std::optional<std::uint32_t> decimal_number(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    constexpr std::uint32_t kBase = 10;
    constexpr auto kMaximum = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t value = 0;
    for (const char kByte : text) {
        if (kByte < '0' || kByte > '9') {
            return std::nullopt;
        }
        const auto kDigit = static_cast<std::uint32_t>(kByte - '0');
        value = value > (kMaximum - kDigit) / kBase ? kMaximum : (value * kBase) + kDigit;
    }
    return value;
}
}
#endif
