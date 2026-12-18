#ifndef OBD2_CMD_CORE_J1939_REQUEST_HPP
#define OBD2_CMD_CORE_J1939_REQUEST_HPP

#include "cmd_core/j1939_pgn.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::j1939 {

inline constexpr std::size_t kReversedRequestLength = 3;

inline constexpr std::uint32_t kDefaultRequestHeaderLow24 = 0xEAFFF9;

[[nodiscard]] std::uint32_t request_header_low24(std::optional<std::uint32_t> configured,
                                                 std::optional<std::uint8_t> tester) noexcept;

void order_request_bytes(std::span<std::uint8_t> bytes, bool at_order) noexcept;

[[nodiscard]] std::optional<Pgn> request_pgn(std::span<const std::uint8_t> bytes,
                                             bool at_order) noexcept;

}

#endif
