#include "cmd_core/hardware_filter.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::size_t kStandardDigits = 3;
constexpr std::size_t kExtendedDigits = 8;
constexpr unsigned int kNibbleBits = 4;
constexpr std::uint32_t kNibbleMask = 0x0F;

[[nodiscard]] bool supported_width(std::size_t digits) {
    return digits == kStandardDigits || digits == kExtendedDigits;
}

[[nodiscard]] std::uint32_t used_bits(std::size_t digits) {
    return digits == kStandardDigits ? kStandardFilterIdMask : kExtendedFilterIdMask;
}
}
std::optional<std::uint32_t> hardware_filter_operand(std::string_view digits) {
    if (!supported_width(digits.size())) {
        return std::nullopt;
    }
    const auto kValue = hex_number(digits);
    if (!kValue) {
        return std::nullopt;
    }
    return *kValue & used_bits(digits.size());
}
std::optional<HardwareFilterOperand> hardware_filter_address(std::string_view digits) {
    if (!supported_width(digits.size())) {
        return std::nullopt;
    }
    std::uint32_t pattern = 0;
    std::uint32_t mask = 0;
    for (const char kByte : digits) {
        pattern <<= kNibbleBits;
        mask <<= kNibbleBits;
        if (kByte == 'X') {
            continue;
        }
        const auto kDigit = hex_digit(kByte);
        if (!kDigit) {
            return std::nullopt;
        }
        pattern |= static_cast<std::uint32_t>(*kDigit);
        mask |= kNibbleMask;
    }
    const auto kIdMask = used_bits(digits.size());
    return HardwareFilterOperand{.pattern = pattern & kIdMask, .mask = mask & kIdMask};
}
bool hardware_filter_manual(const HardwareFilter& filter) {
    return filter.pattern_set || filter.mask_set;
}
bool hardware_filter_complete(const HardwareFilter& filter) {
    return filter.pattern_set && filter.mask_set;
}
bool hardware_filter_accepts(const HardwareFilter& filter, const can::Frame& frame) {
    return hardware_filter_complete(filter) && ((frame.id ^ filter.pattern) & filter.mask) == 0;
}
std::optional<can::AcceptanceFilter> hardware_acceptance_filter(const HardwareFilter& filter) {
    if (!hardware_filter_complete(filter)) {
        return std::nullopt;
    }
    return can::AcceptanceFilter{.pattern = filter.pattern, .mask = filter.mask};
}
can::BusOptions with_hardware_acceptance(const HardwareFilter& filter,
                                         can::ReceiveIdWidth receive_id_width,
                                         can::BusOptions options) {
    options.acceptance = hardware_acceptance_filter(filter);
    options.receive_id_width = receive_id_width;
    return options;
}
}
