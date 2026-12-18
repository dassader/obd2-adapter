#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/stpx.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::string_view kPrefix = "STPX";
constexpr std::size_t kValueOffset = 2;
constexpr std::size_t kStandardHeaderDigits = 3;
constexpr std::string_view kKeys = "HDLTRXF";

std::optional<std::uint32_t> number(std::string_view value, std::uint32_t maximum, bool hex) {
    const auto kParsed = hex ? hex_number(value) : decimal_number(value);
    return kParsed && *kParsed <= maximum ? kParsed : std::nullopt;
}
bool header(std::string_view value, StpxParameters& parameters) {
    const auto kId = number(value, can::kExtendedIdMask, true);
    if (!kId) {
        return false;
    }
    parameters.header = can::Route{.id = *kId, .extended = value.size() > kStandardHeaderDigits};
    return parameters.header->extended || *kId <= can::kStandardIdMask;
}
bool decimal_parameter(char key, std::string_view value, StpxParameters& parameters) {
    const std::uint32_t kMaximum = key == 'R' ? std::numeric_limits<std::uint8_t>::max()
                                              : std::numeric_limits<std::uint16_t>::max();
    const auto kParsed = number(value, kMaximum, false);
    if (!kParsed) {
        return false;
    }
    if (key == 'R') {
        parameters.responses = static_cast<std::uint8_t>(*kParsed);
    } else {
        parameters.timeout_ms = static_cast<std::uint16_t>(*kParsed);
    }
    return true;
}
bool parameter(char key, std::string_view value, StpxParameters& parameters) {
    switch (key) {
    case 'H':
        return header(value, parameters);
    case 'D':
        parameters.data = value;
        return value.size() % kValueOffset == 0 &&
               std::ranges::all_of(value, [](char byte) { return hex_digit(byte).has_value(); });
    case 'L':
        parameters.length = decimal_number(value);
        return parameters.length.has_value();
    case 'T':
    case 'R':
        return decimal_parameter(key, value, parameters);
    case 'X': {
        const auto kByte = number(value, std::numeric_limits<std::uint8_t>::max(), true);
        parameters.extension =
            kByte ? std::optional{static_cast<std::uint8_t>(*kByte)} : std::nullopt;
        return parameters.extension.has_value();
    }
    case 'F':
        return hex_number(value).has_value();
    default:
        return false;
    }
}
bool consume(std::string_view field, std::uint32_t& seen, StpxParameters& parameters) {
    if (field.size() < kValueOffset || field.at(1) != ':') {
        return false;
    }
    const auto kIndex = kKeys.find(field.front());
    if (kIndex == std::string_view::npos) {
        return false;
    }
    const auto kBit = std::uint32_t{1} << kIndex;
    if ((seen & kBit) != 0 || !parameter(field.front(), field.substr(kValueOffset), parameters)) {
        return false;
    }
    seen |= kBit;
    return true;
}
}
std::optional<StpxParameters> parse_stpx(std::string_view token) {
    if (!token.starts_with(kPrefix)) {
        return std::nullopt;
    }
    token.remove_prefix(kPrefix.size());
    StpxParameters parameters;
    std::uint32_t seen = 0;
    for (;;) {
        const auto kDelimiter = token.find(',');
        if (!consume(token.substr(0, kDelimiter), seen, parameters)) {
            return std::nullopt;
        }
        if (kDelimiter == std::string_view::npos) {
            break;
        }
        token.remove_prefix(kDelimiter + 1);
    }
    constexpr std::uint32_t kDataBit = 1U << 1U;
    const bool kHasData = (seen & kDataBit) != 0;
    return kHasData != parameters.length.has_value() ? std::optional{parameters} : std::nullopt;
}
}
