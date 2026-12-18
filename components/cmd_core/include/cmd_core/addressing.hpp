#ifndef OBD2_CMD_CORE_ADDRESSING_HPP
#define OBD2_CMD_CORE_ADDRESSING_HPP
#include "can_core/bus.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
enum class AddressFormat : std::uint8_t { kNormal, kExtended, kMixed };
enum class AddressingOrigin : std::uint8_t { kNative, kAtCea };

struct CanAddressing {
    AddressFormat format{AddressFormat::kNormal};
    std::uint8_t target{};

    AddressingOrigin origin{AddressingOrigin::kNative};
};
[[nodiscard]] inline bool uses_address_extension(const CanAddressing& addressing) {
    return addressing.format != AddressFormat::kNormal;
}
[[nodiscard]] inline std::optional<std::uint8_t>
transmit_extension(const CanAddressing& addressing) {
    return uses_address_extension(addressing) ? std::optional{addressing.target} : std::nullopt;
}

[[nodiscard]] std::uint32_t mixed_transmit_identifier(std::uint32_t identifier);

[[nodiscard]] std::optional<can::Frame> addressed_request(can::Frame payload,
                                                          const CanAddressing& addressing,
                                                          bool generate_pci, bool variable_dlc);
}
#endif
