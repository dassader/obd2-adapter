#ifndef OBD2_CMD_CORE_HARDWARE_FILTER_HPP
#define OBD2_CMD_CORE_HARDWARE_FILTER_HPP

#include "can_core/bus.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {

inline constexpr std::uint32_t kStandardFilterIdMask = 0x7FF;
inline constexpr std::uint32_t kExtendedFilterIdMask = 0x1FFFFFFF;

struct HardwareFilter {
    std::uint32_t pattern{};
    std::uint32_t mask{};
    bool pattern_set{false};
    bool mask_set{false};
};

[[nodiscard]] bool hardware_filter_manual(const HardwareFilter& filter);
[[nodiscard]] bool hardware_filter_complete(const HardwareFilter& filter);

[[nodiscard]] bool hardware_filter_accepts(const HardwareFilter& filter, const can::Frame& frame);

[[nodiscard]] std::optional<can::AcceptanceFilter>
hardware_acceptance_filter(const HardwareFilter& filter);

[[nodiscard]] can::BusOptions with_hardware_acceptance(const HardwareFilter& filter,
                                                       can::ReceiveIdWidth receive_id_width,
                                                       can::BusOptions options);

struct HardwareFilterOperand {
    std::uint32_t pattern{};
    std::uint32_t mask{};
};

[[nodiscard]] std::optional<std::uint32_t> hardware_filter_operand(std::string_view digits);

[[nodiscard]] std::optional<HardwareFilterOperand> hardware_filter_address(std::string_view digits);
}

#endif
