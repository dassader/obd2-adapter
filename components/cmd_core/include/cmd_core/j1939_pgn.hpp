#ifndef OBD2_CMD_CORE_J1939_PGN_HPP
#define OBD2_CMD_CORE_J1939_PGN_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::j1939 {

inline constexpr std::uint32_t kPgnMask = 0x3FFFF;
inline constexpr std::uint32_t kPdu1PgnMask = 0x3FF00;
inline constexpr std::uint8_t kPdu1MaximumFormat = 0xEF;
inline constexpr std::uint8_t kBroadcastAddress = 0xFF;
inline constexpr std::size_t kPgnTextLength = 5;
inline constexpr std::size_t kByteHexDigits = 2;
inline constexpr std::size_t kMinimumPgnHexDigits = 4;
inline constexpr std::size_t kMaximumPgnHexDigits = 6;

struct Pgn {
    std::uint32_t value{};
};

[[nodiscard]] inline bool operator==(const Pgn& left, const Pgn& right) noexcept {
    return left.value == right.value;
}

struct CanAddress {
    std::uint8_t source{};
    std::uint8_t destination{kBroadcastAddress};
};

struct CanIdFields {
    std::uint8_t priority{};
    Pgn pgn;
    std::uint8_t source{};
    std::uint8_t destination{kBroadcastAddress};
    bool pdu1{};
    std::uint32_t raw{};
};

[[nodiscard]] std::optional<Pgn> parse_pgn(std::string_view text) noexcept;

[[nodiscard]] std::optional<std::uint8_t> parse_hex_byte(std::string_view text);

[[nodiscard]] bool is_pdu1(Pgn pgn) noexcept;

[[nodiscard]] Pgn canonical_pgn(std::uint32_t value) noexcept;

[[nodiscard]] std::optional<std::uint32_t> encode_can_id(std::uint8_t priority, Pgn pgn,
                                                         CanAddress address) noexcept;

[[nodiscard]] std::optional<CanIdFields> decode_can_id(std::uint32_t id, bool extended) noexcept;

[[nodiscard]] std::array<char, kPgnTextLength> pgn_digits(Pgn pgn);
[[nodiscard]] std::string_view pgn_text(std::array<char, kPgnTextLength>& storage, Pgn pgn);
}

#endif
