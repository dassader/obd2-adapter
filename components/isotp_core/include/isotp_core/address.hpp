#ifndef OBD2_ISOTP_CORE_ADDRESS_HPP
#define OBD2_ISOTP_CORE_ADDRESS_HPP
#include "can_core/bus.hpp"

#include <cstdint>
#include <optional>
namespace obd2::isotp {
struct Address {
    std::uint32_t id{};
    bool extended{false};
    std::optional<std::uint8_t> extension;
};
[[nodiscard]] inline bool valid_address(const Address& address) {
    return address.id <= (address.extended ? can::kExtendedIdMask : can::kStandardIdMask);
}
[[nodiscard]] inline bool matches_address(const Address& address, const can::Frame& frame) {
    return can::valid_frame(frame) && !frame.remote && frame.id == address.id &&
           frame.extended == address.extended &&
           (!address.extension || (frame.dlc != 0 && frame.data.at(0) == *address.extension));
}
}
#endif
