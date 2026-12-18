#ifndef OBD2_ISOTP_CORE_PCI_HPP
#define OBD2_ISOTP_CORE_PCI_HPP
#include "can_core/bus.hpp"

#include <cstdint>
#include <optional>
#include <span>
namespace obd2::isotp {
enum class Kind : std::uint8_t { kSingle, kFirst, kConsecutive, kFlow };
enum class FlowStatus : std::uint8_t { kContinue, kWait, kOverflow };
enum class ZeroSingle : std::uint8_t { kReject, kAllow };

struct Pci {
    Kind kind{Kind::kSingle};
    std::uint32_t message_length{};
    std::uint8_t data_offset{};
    std::uint8_t data_size{};
    std::uint8_t sequence{};
    FlowStatus flow_status{FlowStatus::kContinue};
    std::uint8_t block_size{};
    std::uint8_t separation_time{};
    bool extended_length{false};
};

[[nodiscard]] std::optional<Pci> decode(const can::Frame& frame, bool address_extension = false,
                                        ZeroSingle zero = ZeroSingle::kReject);

[[nodiscard]] std::optional<can::Frame>
single_frame(std::span<const std::uint8_t> data, std::optional<std::uint8_t> address = std::nullopt,
             std::optional<std::uint8_t> filler = std::nullopt);
}
#endif
