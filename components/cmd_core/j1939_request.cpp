#include "cmd_core/j1939_request.hpp"

#include "cmd_core/j1939_pgn.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace obd2::j1939 {

std::uint32_t request_header_low24(std::optional<std::uint32_t> configured,
                                   std::optional<std::uint8_t> tester) noexcept {
    constexpr std::uint32_t kSourceByteMask = 0xFF;
    const auto kBase = configured.value_or(kDefaultRequestHeaderLow24);
    return tester ? (kBase & ~kSourceByteMask) | *tester : kBase;
}

void order_request_bytes(std::span<std::uint8_t> bytes, bool at_order) noexcept {
    if (!at_order || bytes.size() != kReversedRequestLength) {
        return;
    }
    constexpr std::size_t kFirst = 0;
    constexpr std::size_t kLast = kReversedRequestLength - 1;
    std::swap(bytes[kFirst], bytes[kLast]);
}

std::optional<Pgn> request_pgn(std::span<const std::uint8_t> bytes, bool at_order) noexcept {
    constexpr unsigned int kHighByteShift = 16;
    constexpr unsigned int kMiddleByteShift = 8;
    constexpr std::size_t kLastIndex = 2;
    constexpr std::size_t kMiddleIndex = 1;
    if (bytes.size() != kReversedRequestLength) {
        return std::nullopt;
    }
    auto first = bytes[0];
    const auto kMiddle = bytes[kMiddleIndex];
    auto last = bytes[kLastIndex];
    if (at_order) {
        std::swap(first, last);
    }
    const auto kPgn = (static_cast<std::uint32_t>(last) << kHighByteShift) |
                      (static_cast<std::uint32_t>(kMiddle) << kMiddleByteShift) |
                      static_cast<std::uint32_t>(first);
    return canonical_pgn(kPgn);
}

}
