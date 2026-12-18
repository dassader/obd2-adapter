#include "config_core/store.hpp"

#include <algorithm>
#include <optional>
#include <string_view>
namespace obd2::config {
bool valid_identifier(const Identifier& identifier) {
    constexpr char kFirstPrintable = ' ';
    constexpr char kLastPrintable = '~';
    return std::ranges::all_of(identifier.bytes, [](char byte) noexcept {
        return byte >= kFirstPrintable && byte <= kLastPrintable;
    });
}
std::optional<Identifier> identifier(std::string_view text) {
    if (text.size() != kIdentifierSize) {
        return std::nullopt;
    }
    Identifier result;
    std::ranges::copy(text, result.bytes.begin());
    return valid_identifier(result) ? std::optional{result} : std::nullopt;
}
}
