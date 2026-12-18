#include "cmd_core/addressing.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/flow_control.hpp"
#include "isotp_core/pci.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
namespace obd2::cmd {
std::uint32_t mixed_transmit_identifier(std::uint32_t identifier) {
    constexpr std::uint32_t kFormatMask = 0x00FF0000;
    constexpr std::uint32_t kNormalFunctional = 0x00DB0000;
    constexpr std::uint32_t kMixedFunctional = 0x00CD0000;
    constexpr std::uint32_t kMixedPhysical = 0x00CE0000;
    const auto kFormat = identifier & kFormatMask;
    const bool kFunctional = kFormat == kNormalFunctional || kFormat == kMixedFunctional;
    return (identifier & ~kFormatMask) | (kFunctional ? kMixedFunctional : kMixedPhysical);
}

namespace {
bool valid_payload(const can::Frame& payload, bool generate_pci) {
    return can::valid_frame(payload) && !payload.remote && (payload.dlc != 0 || !generate_pci);
}
bool prepend_extension(can::Frame& payload, std::uint8_t target) {
    if (payload.dlc == can::kMaximumDataLength) {
        return false;
    }
    for (auto index = std::size_t{payload.dlc}; index != 0; --index) {
        payload.data.at(index) = payload.data.at(index - 1);
    }
    payload.data.front() = target;
    ++payload.dlc;
    return true;
}
}
std::optional<can::Frame> addressed_request(can::Frame payload, const CanAddressing& addressing,
                                            bool generate_pci, bool variable_dlc) {
    if (!valid_payload(payload, generate_pci)) {
        return std::nullopt;
    }
    if (generate_pci) {
        const auto kFiller = variable_dlc ? std::nullopt : std::optional{kDefaultCanFiller};
        auto encoded = isotp::single_frame(std::span{payload.data}.first(payload.dlc),
                                           transmit_extension(addressing), kFiller);
        if (encoded) {
            encoded->id = payload.id;
            encoded->extended = payload.extended;
        }
        return encoded;
    }
    if (uses_address_extension(addressing) && !prepend_extension(payload, addressing.target)) {
        return std::nullopt;
    }
    if (!variable_dlc) {
        std::ranges::fill(std::span{payload.data}.subspan(payload.dlc), kDefaultCanFiller);
        payload.dlc = static_cast<std::uint8_t>(can::kMaximumDataLength);
    }
    return payload;
}
}
