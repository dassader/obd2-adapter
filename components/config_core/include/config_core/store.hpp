#ifndef OBD2_CONFIG_CORE_STORE_HPP
#define OBD2_CONFIG_CORE_STORE_HPP
#include "config_core/read_state.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::config {
inline constexpr std::size_t kIdentifierSize = 12;
struct Identifier {
    std::array<char, kIdentifierSize> bytes{};
};
[[nodiscard]] bool valid_identifier(const Identifier& identifier);
[[nodiscard]] std::optional<Identifier> identifier(std::string_view text);
struct IdentifierRead {
    ReadState state{ReadState::kUnavailable};
    Identifier value{};
};
enum class ProgramResult : std::uint8_t { kStored, kAlreadyProgrammed, kUnavailable };

class Store {
  public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    Store(Store&&) = delete;
    Store& operator=(Store&&) = delete;
    virtual ~Store() = default;
    [[nodiscard]] virtual IdentifierRead read_identifier() = 0;

    [[nodiscard]] virtual ProgramResult program_identifier(const Identifier& identifier) = 0;
};
}
#endif
