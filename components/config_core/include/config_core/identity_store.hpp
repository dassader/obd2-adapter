#ifndef OBD2_CONFIG_CORE_IDENTITY_STORE_HPP
#define OBD2_CONFIG_CORE_IDENTITY_STORE_HPP
#include "config_core/read_state.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::config {

inline constexpr std::size_t kAtiTextMax = 31;
inline constexpr std::size_t kDescriptionTextMax = 47;
inline constexpr std::size_t kIdentityTextCapacity = kDescriptionTextMax;

inline constexpr std::string_view kProductAtiText = "ESP32";
inline constexpr std::string_view kProductDescriptionText = "ESP32 TWAI";
static_assert(!kProductAtiText.empty() && kProductAtiText.size() <= kAtiTextMax);
static_assert(!kProductDescriptionText.empty() &&
              kProductDescriptionText.size() <= kDescriptionTextMax);

enum class IdentitySlot : std::uint8_t { kAti, kDescription, kSti, kManufacturer };

[[nodiscard]] constexpr std::size_t identity_text_max(IdentitySlot slot) noexcept {
    return slot == IdentitySlot::kAti || slot == IdentitySlot::kSti ? kAtiTextMax
                                                                    : kDescriptionTextMax;
}

struct IdentityText {
    std::array<char, kIdentityTextCapacity> bytes{};
    std::size_t length{};
};

[[nodiscard]] std::string_view identity_view(const IdentityText& text) noexcept;
[[nodiscard]] bool identity_equal(const IdentityText& left, const IdentityText& right) noexcept;
[[nodiscard]] bool valid_identity_text(const IdentityText& text, std::size_t maximum) noexcept;

[[nodiscard]] std::optional<IdentityText> identity_text(std::string_view text, std::size_t maximum);

[[nodiscard]] constexpr std::string_view identity_default(IdentitySlot slot) noexcept {
    if (slot == IdentitySlot::kManufacturer) {
        return {};
    }
    return slot == IdentitySlot::kDescription ? kProductDescriptionText : kProductAtiText;
}

struct IdentityTextRead {
    ReadState state{ReadState::kUnavailable};
    IdentityText value{};
};

[[nodiscard]] std::optional<std::string_view> identity_response(const IdentityTextRead& read,
                                                                IdentitySlot slot) noexcept;

enum class IdentityWriteResult : std::uint8_t { kStored, kUnavailable };

class IdentityStore {
  public:
    IdentityStore() = default;
    IdentityStore(const IdentityStore&) = delete;
    IdentityStore& operator=(const IdentityStore&) = delete;
    IdentityStore(IdentityStore&&) = delete;
    IdentityStore& operator=(IdentityStore&&) = delete;
    virtual ~IdentityStore() = default;
    [[nodiscard]] virtual IdentityTextRead read_identity(IdentitySlot slot) = 0;

    [[nodiscard]] virtual IdentityWriteResult store_identity(IdentitySlot slot,
                                                             const IdentityText& text) = 0;
};
}
#endif
